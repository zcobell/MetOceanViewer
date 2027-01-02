// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// One fetch on the Network's thread (docs/providers-design.md §6.3): a job
// runs fetch's sans-IO machine (one stage or Then's two), performs its
// steps and feeds back what happened. Private to the providers; in detail/
// so the tests can run toy plans through it.
//
// - Steps run from a queue, never re-entrantly: an event (a completion, a
//   timer, a parse) is posted to the job and handled when the loop next
//   runs it, so no call into the machine happens inside another.
// - One QPromise per job. The job adds the result before finish() unless
//   the promise was cancelled (a finished promise without a result crashes
//   its continuation, §1.5).
// - Cancellation: cancelChain() on the caller's future cancels the promise;
//   a QFutureWatcher turns that into event::Cancel. A parse or the merge
//   stops through its StopToken (its own flag, or the promise cancelled or
//   finished).
// - Parses and the merge run on the global pool with values moved in and
//   out (the body, the target, the parts). The merge also makes the
//   cache's copy there, and only when the cache would keep it, so the
//   Network's thread never copies a value. Their continuations come back
//   to this job (QFuture::then with the job as context), which Qt drops if
//   the job is gone; they take the future and move its result out
//   (take_finished), as every continuation here does: Qt hands a continuation
//   that takes the value a copy.
// - Finish: the promise finishes last. A continuation in the caller with
//   a context on this thread runs inside finish(), and may start the next
//   fetch: by then the job is retired and holds nothing.

#include <QFuture>
#include <QFutureWatcher>
#include <QMetaObject>
#include <QObject>
#include <QPromise>
#include <QThread>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#include <QtGlobal>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <ranges>
#include <set>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/gate.hpp"
#include "mov/fetch/machine.hpp"
#include "mov/fetch/origin.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/fetch/progress.hpp"
#include "mov/fetch/retry.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/wire/origin_table.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/detail/promise.hpp"
#include "mov/providers/detail/result_cache.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/progress.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/providers/transport.hpp"

namespace mov::providers::detail {

/// What a job may ask of its Network (and nothing else may).
struct NetworkAccess {
  [[nodiscard]] static fetch::JobId next_job_id(Network& n) {
    return fetch::JobId{n.next_job_++};
  }
  static void add(Network& n, std::unique_ptr<JobBase> job);
  /// The job finished: its tickets are withdrawn and it is deleted later.
  static void retire(Network& n, fetch::JobId job);
  static void enqueue(Network& n, fetch::Ticket ticket);
  static void release(Network& n, fetch::JobId job, fetch::ExchangeId id);
  static void cool_down(Network& n, fetch::Origin origin,
                        std::chrono::milliseconds pause, fetch::PauseFrom from);
  /// What is left of a pause `host`'s server asked for; 0 without one.
  [[nodiscard]] static std::chrono::milliseconds held_for(const Network& n,
                                                          fetch::Host host);
  /// `listener` got an answer or a good part of one from `origin`'s host: a
  /// sign of life for every other job that waits for that host at the gate.
  static void heard(Network& n, fetch::Origin origin, fetch::JobId listener);
  [[nodiscard]] static HttpRequest request(const Network& n,
                                           const fetch::WireRequest& wire,
                                           fetch::Origin origin);
  [[nodiscard]] static Exchange start(Network& n, HttpRequest request,
                                      QObject* receiver, Transport::Done done,
                                      Transport::Received received);
  [[nodiscard]] static core::Time now(const Network& n) { return n.now(); }
  [[nodiscard]] static fetch::Jitter jitter(Network& n) {
    return fetch::Jitter::from_bits(n.jitter_());
  }
  [[nodiscard]] static ResultCache& cache(Network& n) { return *n.cache_; }
  [[nodiscard]] static fetch::Options options(const Network& n,
                                              const FetchOptions& o) {
    fetch::Options out;
    out.strictness = o.strictness;
    out.retry = o.retry.value_or(n.options_.retry);
    // A timeout is monotonic: the Network's clock is steady from its start.
    if (o.timeout) {
      out.deadline = n.now() + *o.timeout;
    }
    out.priority = o.priority;
    return out;
  }
};

/// A job as the Network sees it.
class JobBase : public QObject {
 public:
  JobBase(Network& network, fetch::JobId id);
  JobBase(const JobBase&) = delete;
  JobBase& operator=(const JobBase&) = delete;
  JobBase(JobBase&&) = delete;
  JobBase& operator=(JobBase&&) = delete;
  ~JobBase() override;

  /// The gate let exchange `id` start.
  virtual void admitted(fetch::ExchangeId id) = 0;
  /// Another job heard from `host`.
  virtual void host_heard(fetch::Host host) = 0;
  /// The gate was called: a host may be held now, or for longer, or no more.
  virtual void gate_changed() = 0;
  /// The Network is going away: abort everything, cancel the promise.
  virtual void shut_down() noexcept = 0;

  [[nodiscard]] fetch::JobId id() const noexcept { return id_; }
  [[nodiscard]] static std::size_t live() noexcept;

 protected:
  [[nodiscard]] Network& network() noexcept { return network_; }
  [[nodiscard]] const Network& network() const noexcept { return network_; }

 private:
  Network& network_;
  fetch::JobId id_;
};

/// Runs `f` through fetch::guarded: an exception becomes an Error value,
/// OutOfMemory for std::bad_alloc and TaskFailed for anything else
/// (fetch::error_of).
template <class R, class F>
[[nodiscard]] std::expected<R, fetch::Error> guarded_fetch(F&& f) noexcept {
  auto call = [&]() -> std::expected<R, fetch::Error> {
    return std::forward<F>(f)();
  };
  auto on_throw =
      [](fetch::Thrown thrown) noexcept -> std::expected<R, fetch::Error> {
    return std::unexpected{fetch::error_of(thrown)};
  };
  return fetch::guarded(call, on_throw);
}

/// How a job hands its value to the result cache; absent when the cache
/// is off or the request is not cacheable.
template <class V>
struct CacheStore {
  /// Whether the cache would keep `value` (on the pool, before the copy
  /// is made: a value the cache would refuse is never copied).
  std::function<bool(const V&)> fits;
  /// Inserts the copy (on the Network's thread).
  std::function<void(Cached<V>)> insert;
};

/// One fetch of `Plan` (fetch::OneStage or TwoStages); `project` turns the
/// plan's value into the provider's `Out` (a move, cheap); `store`, when
/// set, caches a complete result; `term` says how long the service has nothing
/// newer.
template <class Plan, class Out>
class Job final : public JobBase {
 public:
  using Value = typename Plan::Value;
  using Result = providers::Result<Out>;
  using Project = std::function<Out(Value&&)>;
  using Store = std::optional<CacheStore<Value>>;

  Job(Network& network, fetch::JobId id, Project project, Store store,
      CacheTerm term)
      : JobBase{network, id},
        project_{std::move(project)},
        store_{std::move(store)},
        term_{term} {
    QObject::connect(&watcher_, &QFutureWatcher<Result>::canceled, this,
                     [this] { post(fetch::event::Cancel{}); });
  }
  Job(const Job&) = delete;
  Job& operator=(const Job&) = delete;
  Job(Job&&) = delete;
  Job& operator=(Job&&) = delete;
  ~Job() override { stop_tasks(); }

  [[nodiscard]] QFuture<Result> future() { return promise_.future(); }
  /// What the head's ProgressView reads.
  [[nodiscard]] std::shared_ptr<ProgressFeed> progress_feed() const {
    return progress_;
  }

  /// Starts the machine and performs its first steps.
  void begin(typename Plan::Request request, fetch::Options options) {
    stepping_ = true;
    longest_pause_ = options.retry.max_retry_after();
    promise_.start();
    watcher_.setFuture(promise_.future());
    began_ = NetworkAccess::now(network());
    auto started = Plan::start(std::move(request), options, began_);
    machine_.emplace(std::move(started.machine));
    perform_all(started.steps);
    stepping_ = false;
    tell_activity();
  }

  void admitted(fetch::ExchangeId id) override {
    const auto it = pending_.find(id.value);
    if (it == pending_.end()) {
      // Not ours any more (aborted): its place goes back at once.
      NetworkAccess::release(network(), this->id(), id);
      return;
    }
    HttpRequest request = std::move(it->second);
    pending_.erase(it);
    const fetch::Origin origin = request.origin;
    exchanges_.emplace(
        id.value,
        InFlight{
            .exchange = NetworkAccess::start(
                network(), std::move(request), this,
                [this, id](Completion c) { on_completed(id, std::move(c)); },
                [this, id](std::uint64_t bytes) { on_received(id, bytes); }),
            .origin = origin});
    tell_activity();
  }

  void host_heard(fetch::Host host) override {
    if (std::ranges::any_of(pending_ | std::views::values,
                            [host](const HttpRequest& r) {
                              return fetch::host_of(r.origin) == host;
                            })) {
      tell_sign_of_life();
    }
  }

  void gate_changed() override {
    give_up_at_the_gate();
    tell_activity();
  }

  void shut_down() noexcept override {
    exchanges_.clear();
    pending_.clear();
    bodies_.clear();
    stop_tasks();
    if (not finished_) {
      finished_ = true;
      promise_.future().cancel();
      promise_.finish();
    }
  }

 private:
  using Specs = typename Plan::Specs;
  using Event = typename Plan::Event;
  using FinalSpec = std::tuple_element_t<std::tuple_size_v<Specs> - 1, Specs>;

  /// An exchange under way: its body's bytes so far.
  struct InFlight {
    Exchange exchange;
    fetch::Origin origin;
    std::uint64_t received = 0;
  };

  // ---- events ---------------------------------------------------------------

  /// Queues an event; the loop hands it to the machine (never re-entrant).
  /// `completed`: the exchange whose gate place frees once the machine has
  /// seen the event (so a 429's cool-down reaches the gate before the
  /// next exchange to that origin is admitted), and whose body is dropped
  /// unless the machine asked to parse it. Of an origin that says its limits
  /// in the body that is the Parsed, and else the Completed.
  void post(Event e,
            std::optional<fetch::ExchangeId> completed = std::nullopt) {
    if (finished_) {
      return;
    }
    events_.push_back(Queued{.event = std::move(e), .completed = completed});
    if (not drain_posted_) {
      drain_posted_ = true;
      QMetaObject::invokeMethod(
          this, [this] { drain(); }, Qt::QueuedConnection);
    }
  }

  void drain() {
    drain_posted_ = false;
    stepping_ = true;
    while (not events_.empty() and not finished_) {
      Queued q = std::move(events_.front());
      events_.pop_front();
      auto steps =
          // begin() made it: an event comes from a step of the machine.
          // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
          machine_->on(std::move(q.event), NetworkAccess::now(network()),
                       NetworkAccess::jitter(network()));
      perform_all(steps);
      if (q.completed) {
        // A body the machine did not parse (a retry, a 304, an absent
        // file) is not kept.
        bodies_.erase(q.completed->value);
        if (not finished_ and not read_in_place_.contains(q.completed->value)) {
          NetworkAccess::release(network(), this->id(), *q.completed);
        }
      }
      tell(activity());
    }
    stepping_ = false;
  }

  /// Hands the machine as withheld the exchanges queued for a host that keeps
  /// quiet for longer than this fetch waits: they fail now, with the true
  /// reason, and not as a stall later. Queued before the pause began or during
  /// it, for the first request or a later one, all come through here.
  void give_up_at_the_gate() {
    for (const fetch::Host host : fetch::every_host) {
      const auto left = NetworkAccess::held_for(network(), host);
      if (left <= longest_pause_) {
        continue;
      }
      const auto withheld = core::to_vector(
          pending_ | std::views::filter([host](const auto& entry) {
            return fetch::host_of(entry.second.origin) == host;
          }) |
          std::views::keys);
      for (const std::uint32_t exchange : withheld) {
        pending_.erase(exchange);
        const fetch::ExchangeId id{exchange};
        post(
            fetch::event::Completed{
                .id = id,
                .outcome =
                    fetch::Withheld{
                        .pause =
                            std::chrono::ceil<std::chrono::seconds>(left)}},
            id);
      }
    }
  }

  /// What the fetch waits for now: the most hopeful of its exchanges, tasks
  /// and pauses.
  [[nodiscard]] fetch::Activity activity() const {
    using fetch::Activity;
    // An event still to be handled is something to come.
    Activity all = events_.empty() and exchanges_.empty() and stops_.empty() and
                           not merge_stop_
                       ? Activity::none
                       : Activity::active;
    for (const fetch::PauseFrom from : pauses_ | std::views::values) {
      all = combine(all, from == fetch::PauseFrom::server ? Activity::held
                                                          : Activity::active);
    }
    for (const HttpRequest& request : pending_ | std::views::values) {
      // None that is queued ranks higher. A fetch of many years queues
      // hundreds, and every call of the gate asks.
      if (all >= Activity::waiting) {
        break;
      }
      const bool held =
          NetworkAccess::held_for(network(), fetch::host_of(request.origin)) >
          std::chrono::milliseconds{0};
      all = combine(all, held ? Activity::held : Activity::waiting);
    }
    return all;
  }

  /// Publishes the progress, once the units are known; the feed drops one that
  /// says nothing new.
  void tell(fetch::Activity now) {
    latest_.activity = now;
    if (not finished_ and planned_) {
      progress_->publish(latest_);
    }
  }

  void tell_activity() {
    if (not stepping_) {
      tell(activity());
    }
  }

  void tell_sign_of_life() {
    ++latest_.signs;
    tell_activity();
  }

  void on_received(fetch::ExchangeId id, std::uint64_t bytes) {
    const auto it = exchanges_.find(id.value);
    if (it == exchanges_.end()) {
      return;  // unreachable: an aborted exchange delivers nothing
    }
    if (bytes == 0) {
      return;
    }
    // Any byte is news to the fetch that reads it, told once a second.
    const core::Time now = NetworkAccess::now(network());
    if (not last_bytes_told_ or now - *last_bytes_told_ >= bytes_told_every) {
      last_bytes_told_ = now;
      tell_sign_of_life();
    }
    InFlight& exchange = it->second;
    const std::uint64_t before = exchange.received;
    exchange.received += bytes;
    if (before / news_to_others != exchange.received / news_to_others) {
      NetworkAccess::heard(network(), exchange.origin, this->id());
    }
  }

  void on_completed(fetch::ExchangeId id, Completion c) {
    const auto exchange = exchanges_.extract(id.value);
    const fetch::Outcome outcome = outcome_of(c);
    if (auto* answered = std::get_if<Answered>(&c)) {
      bodies_.insert_or_assign(id.value, std::move(*answered));
    }
    post(fetch::event::Completed{.id = id, .outcome = outcome}, id);
    if (exchange and std::holds_alternative<Answered>(c)) {
      tell_sign_of_life();
      NetworkAccess::heard(network(), exchange.mapped().origin, this->id());
    }
  }

  // ---- steps ----------------------------------------------------------------

  template <class Steps>
  void perform_all(Steps& steps) {
    for (auto& step : steps) {
      if (finished_) {
        return;
      }
      std::visit([this](auto& s) { this->perform(s); }, step);
    }
  }

  template <class T>
  void perform(fetch::Send<T>& send) {
    using S = fetch::SpecByTarget<T, Specs>;
    pending_.insert_or_assign(
        send.id.value,
        NetworkAccess::request(network(), S::wire(send.target), send.origin));
    NetworkAccess::enqueue(network(), fetch::Ticket{.job = this->id(),
                                                    .exchange = send.id,
                                                    .origin = send.origin,
                                                    .priority = send.priority});
  }

  void perform(fetch::Wait& wait) {
    if (wait.pause) {
      pauses_.insert_or_assign(wait.id.value, *wait.pause);
    }
    QTimer::singleShot(wait.delay, this, [this, timer = wait.id] {
      pauses_.erase(timer.value);
      post(fetch::event::WaitElapsed{.id = timer});
    });
  }

  void perform(fetch::CoolDown& cool) {
    NetworkAccess::cool_down(network(), cool.origin, cool.for_, cool.from);
  }

  template <class T>
  void perform(fetch::Parse<T>& parse) {
    using S = fetch::SpecByTarget<T, Specs>;
    using Parsed = typename S::Parsed;
    using ParseResult = decltype(fetch::event::Parsed<Parsed>::parsed);
    const auto body = bodies_.find(parse.id.value);
    if (body == bodies_.end()) {
      // A Parse follows the Completed that stored its body; were it ever
      // missing, the unit fails rather than the fetch hanging.
      Q_ASSERT_X(false, "fetch", "a Parse without its body");
      post(fetch::event::Parsed<Parsed>{
          .id = parse.id,
          .parsed = std::unexpected{fetch::Error{fetch::TaskFailed{}}}});
      return;
    }
    Answered answered = std::move(body->second);
    bodies_.erase(body);
    if (io::wire::row_of(S::origin(parse.target)).limits_in_body) {
      read_in_place_.insert(parse.id.value);
    }
    auto stop = std::make_shared<std::atomic<bool>>(false);
    stops_.insert_or_assign(parse.id.value, stop);
    QtConcurrent::run([target = parse.target, answered = std::move(answered),
                       token = stop_token(stop)]() noexcept -> ParseResult {
      const auto view = [](const QByteArray& b) {
        return std::string_view{b.constData(),
                                static_cast<std::size_t>(b.size())};
      };
      return guarded_fetch<typename ParseResult::value_type>([&] {
        return S::parse(target,
                        fetch::Body{.text = view(answered.body),
                                    .content_type = view(answered.content_type),
                                    .etag = answered.etag,
                                    .status = answered.response.status},
                        io::ReadContext{.limits = {}, .stop = token});
      });
    }).then(this, [this, id = parse.id](QFuture<ParseResult> f) {
      stops_.erase(id.value);
      const bool has_its_place = read_in_place_.erase(id.value) != 0;
      post(fetch::event::Parsed<Parsed>{.id = id,
                                        .parsed = providers::take_finished(f)},
           has_its_place ? std::optional{id} : std::nullopt);
    });
  }

  template <class R, class P>
  void perform(fetch::Merge<R, P>& merge) {
    using S = fetch::SpecByMerge<fetch::Merge<R, P>, Specs>;
    using Merged = std::expected<io::Read<typename S::Value>, fetch::Error>;
    // The last stage's value is the fetch's: copy it here for the cache.
    constexpr bool is_final = std::is_same_v<S, FinalSpec>;
    struct MergeOut {
      Merged merged;
      std::shared_ptr<const Value> copy;
    };
    merge_stop_ = std::make_shared<std::atomic<bool>>(false);
    std::function<bool(const Value&)> fits;
    if constexpr (is_final) {
      if (store_) {
        fits = store_->fits;
      }
    }
    QtConcurrent::run([request = std::move(merge.request),
                       parts = std::move(merge.in_plan_order),
                       token = stop_token(merge_stop_),
                       fits = std::move(fits)]() mutable noexcept -> MergeOut {
      MergeOut out{.merged = guarded_fetch<io::Read<typename S::Value>>([&] {
                     return S::merge(std::move(request), std::move(parts),
                                     token);
                   }),
                   .copy = nullptr};
      if constexpr (is_final) {
        if (fits and out.merged) {
          try {
            if (fits(out.merged->value)) {
              out.copy = std::make_shared<const Value>(out.merged->value);
            }
          } catch (...) {
            out.copy = nullptr;  // not cached; the fetch still succeeds
          }
        }
      }
      return out;
    }).then(this, [this](QFuture<MergeOut> f) {
      MergeOut out = providers::take_finished(f);
      merge_stop_.reset();
      cache_copy_ = std::move(out.copy);
      post(fetch::event::Merged<typename S::Value>{.value =
                                                       std::move(out.merged)});
    });
  }

  void perform(fetch::Abort& abort) {
    // Two passes: every named exchange is taken out of the job
    // first, then each gives its gate place back. Releasing an in-flight
    // one may admit a queued ticket; none of the aborted ones is left to
    // be admitted (and admitted() releases an id it no longer knows).
    std::vector<fetch::ExchangeId> in_flight;
    std::vector<fetch::ExchangeId> queued;
    for (const fetch::ExchangeId id : abort.exchanges) {
      if (exchanges_.erase(id.value) != 0) {  // its destructor aborts it
        in_flight.push_back(id);
      } else if (pending_.erase(id.value) != 0) {
        queued.push_back(id);
      }
    }
    for (const fetch::ExchangeId id : queued) {
      NetworkAccess::release(network(), this->id(), id);
    }
    for (const fetch::ExchangeId id : in_flight) {
      NetworkAccess::release(network(), this->id(), id);
    }
    for (const fetch::ExchangeId id : abort.parses) {
      if (const auto it = stops_.find(id.value); it != stops_.end()) {
        it->second->store(true);
      }
    }
  }

  // Every change reaches the head's ProgressView (progress.hpp), queued to
  // each watcher; the promise's own progress is not used (Qt drops values
  // that follow one another within 40 ms).
  void perform(const fetch::Units& units) {
    // The plan itself (0 of n) is no sign of life.
    if (units.done != latest_.units.done) {
      ++latest_.signs;
    }
    latest_.units = units;
    planned_ = true;
  }

  template <class V>
  void perform(fetch::Finish<V>& finish) {
    tell(activity());  // the last units, before the result
    finished_ = true;
    if (finish.result and store_ and cache_copy_ and
        complete(finish.result->trail)) {
      store_->insert(Cached<Value>{.value = std::move(cache_copy_),
                                   .trail = finish.result->trail,
                                   .asked = began_});
    }
    cache_copy_.reset();
    Result result =
        std::move(finish.result).transform([this](fetch::Fetched<V> f) {
          return fetch::Fetched<Out>{.value = project_(std::move(f.value)),
                                     .trail = std::move(f.trail),
                                     .newer_from = term_.newer_from(began_)};
        });
    // A finished promise without a result crashes its continuation (§1.5):
    // the result goes in unless the caller cancelled, which cancels the
    // continuations too.
    if (not promise_.isCanceled()) {
      [[maybe_unused]] const bool added = promise_.addResult(std::move(result));
      Q_ASSERT_X(added or promise_.isCanceled(), "fetch",
                 "a job finishes with its result");
    }
    exchanges_.clear();
    pending_.clear();
    bodies_.clear();
    stop_tasks();
    NetworkAccess::retire(network(), this->id());
    // Last: the caller's continuation may run inside finish() and start
    // the next fetch; the job is retired (deleted later) and holds nothing.
    promise_.finish();
  }

  // ---- tasks ----------------------------------------------------------------

  /// A task's stop: its own flag, or the fetch cancelled or over.
  [[nodiscard]] core::StopToken stop_token(
      std::shared_ptr<std::atomic<bool>> flag) {
    return core::StopToken{[flag = std::move(flag), f = promise_.future()] {
      return flag->load() or f.isCanceled() or f.isFinished();
    }};
  }

  void stop_tasks() noexcept {
    for (auto& entry : stops_) {
      entry.second->store(true);
    }
    stops_.clear();
    if (merge_stop_) {
      merge_stop_->store(true);
      merge_stop_.reset();
    }
  }

  Project project_;
  Store store_;
  CacheTerm term_;
  /// begin()'s time.
  core::Time began_{};
  QPromise<Result> promise_;
  QFutureWatcher<Result> watcher_;
  std::shared_ptr<ProgressFeed> progress_ = std::make_shared<ProgressFeed>();
  /// The progress to tell next, as far as it is known (tell()).
  fetch::Progress latest_{};
  /// Whether latest_'s units are known.
  bool planned_ = false;
  /// When bytes were last told as a sign of life.
  std::optional<core::Time> last_bytes_told_;
  /// The longest pause of a host that this fetch waits out.
  std::chrono::milliseconds longest_pause_{0};
  /// How often bytes are told as a sign of life of this fetch: not at every
  /// read, and often against a stall (two minutes), so that a body the
  /// transport accepts (fetch::ExchangeLimits) never looks like one.
  static constexpr std::chrono::seconds bytes_told_every{1};
  /// The bytes of one body that tell those who wait at the gate that the host
  /// still serves. Not its first bytes: a host whose answers begin and never
  /// end would keep them waiting for as long as all its exchanges take to die.
  static constexpr std::uint64_t news_to_others = std::uint64_t{1} << 16;
  struct Queued {
    Event event;
    std::optional<fetch::ExchangeId> completed;
  };

  std::optional<typename Plan::Machine> machine_;
  std::deque<Queued> events_;
  bool drain_posted_ = false;
  /// The machine's steps are being performed: what the job waits for is only
  /// known after the last.
  bool stepping_ = false;
  bool finished_ = false;
  /// Requests waiting for the gate, by exchange id.
  std::map<std::uint32_t, HttpRequest> pending_;
  /// Exchanges in flight; destroying one aborts it.
  std::map<std::uint32_t, InFlight> exchanges_;
  /// The pauses running, by timer.
  std::map<std::uint32_t, fetch::PauseFrom> pauses_;
  /// Responses until their event is handled (and parsed, if asked).
  std::map<std::uint32_t, Answered> bodies_;
  /// The exchanges whose body is being read and whose place at the gate is not
  /// free yet (OriginRow::limits_in_body).
  std::set<std::uint32_t> read_in_place_;
  /// Stop flags of the parses in flight, and of the merge.
  std::map<std::uint32_t, std::shared_ptr<std::atomic<bool>>> stops_;
  std::shared_ptr<std::atomic<bool>> merge_stop_;
  /// The cache's copy of the final value, made by the merge task.
  std::shared_ptr<const Value> cache_copy_;
};

/// Ends the process when the caller is not on the Network's thread (every
/// provider fetch), in release builds too: a fetch from another thread
/// would race on the jobs, the gate and the cache, so it is a programming
/// error that stops at once (qFatal) rather than a failed future.
inline void assert_on_network_thread(const Network& network) {
  if (QThread::currentThread() != network.thread()) {
    qFatal("fetch: a provider fetches on its Network's thread only");
  }
}

/// Starts a job of `Plan` on the Network's thread and returns its future.
template <class Plan, class Out>
[[nodiscard]] Head<Result<Out>> start_job(
    Network& network, typename Plan::Request request,
    const FetchOptions& options, typename Job<Plan, Out>::Project project,
    typename Job<Plan, Out>::Store store = std::nullopt,
    CacheTerm term = {.settled = true}) {
  assert_on_network_thread(network);
  auto job = std::make_unique<Job<Plan, Out>>(
      network, NetworkAccess::next_job_id(network), std::move(project),
      std::move(store), term);
  Job<Plan, Out>& ref = *job;
  QFuture<Result<Out>> future = ref.future();
  std::shared_ptr<ProgressFeed> progress = ref.progress_feed();
  NetworkAccess::add(network, std::move(job));
  ref.begin(std::move(request), NetworkAccess::options(network, options));
  return HeadAccess::make(std::move(future), network.thread(),
                          std::move(progress));
}

/// A cache hit as the consumer's own value: copied and projected on the
/// pool, never on the Network's thread, and handed over through a promise
/// that is finished on the Network's thread, as a job's is. So a
/// consumer's head never finishes on a pool thread, and a cancel of the
/// consumer's chain reaches this promise and stops there, never walking
/// into a pool task (docs/gui-design.md §3.4, rule 2).
///
/// A hit cancelled before its copy starts (the consumer selected another
/// station) is not copied: the task sees the consumer's future cancelled
/// and returns nothing. A cancelled promise gets no result. If the Network
/// goes first, Qt destroys the hand-over with it (on the Network's thread),
/// and the promise's destructor cancels and finishes the future, so a copy
/// not yet started is skipped too.
template <class V, class Out, class F>
[[nodiscard]] Head<Result<Out>> from_cache(Network& network, Hit<V> hit,
                                           F project) {
  QPromise<Result<Out>> promise;
  promise.start();
  QFuture<Result<Out>> future = promise.future();
  std::ignore =
      QtConcurrent::run([hit = std::move(hit.cached), term = hit.term,
                         project = std::move(project),
                         wanted =
                             future]() noexcept -> std::optional<Result<Out>> {
        if (wanted.isCanceled()) {
          return std::nullopt;
        }
        auto copy = guarded_fetch<fetch::Fetched<Out>>([&] {
          return fetch::Fetched<Out>{.value = project(V{*hit.value}),
                                     .trail = hit.trail,
                                     .cached_at = hit.asked,
                                     .newer_from = term.newer_from(hit.asked)};
        });
        if (not copy) {
          return Result<Out>{std::unexpected{fetch::Failure{
              .error = std::move(copy).error(), .unit = std::nullopt}}};
        }
        return Result<Out>{*std::move(copy)};
      })
          .then(&network,
                [promise = std::move(promise)](
                    QFuture<std::optional<Result<Out>>> copied) mutable {
                  std::optional<Result<Out>> result =
                      providers::take_finished(copied);
                  if (result and not promise.isCanceled()) {
                    add_result_or_die(promise, *std::move(result));
                  }
                  promise.finish();
                });
  return HeadAccess::make(std::move(future), network.thread());
}

}  // namespace mov::providers::detail
