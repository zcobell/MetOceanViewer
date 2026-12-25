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
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/gate.hpp"
#include "mov/fetch/machine.hpp"
#include "mov/fetch/retry.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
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
                        std::chrono::milliseconds pause);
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
  /// The Network is going away: abort everything, cancel the promise.
  virtual void shut_down() noexcept = 0;

  [[nodiscard]] fetch::JobId id() const noexcept { return id_; }
  [[nodiscard]] static std::size_t live() noexcept;

 protected:
  [[nodiscard]] Network& network() noexcept { return network_; }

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
/// set, caches a complete result.
template <class Plan, class Out>
class Job final : public JobBase {
 public:
  using Value = typename Plan::Value;
  using Result = providers::Result<Out>;
  using Project = std::function<Out(Value&&)>;
  using Store = std::optional<CacheStore<Value>>;

  Job(Network& network, fetch::JobId id, Project project, Store store)
      : JobBase{network, id},
        project_{std::move(project)},
        store_{std::move(store)} {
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
    promise_.start();
    watcher_.setFuture(promise_.future());
    auto started =
        Plan::start(std::move(request), options, NetworkAccess::now(network()));
    machine_.emplace(std::move(started.machine));
    perform_all(started.steps);
    tell_queued();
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
    exchanges_.emplace(
        id.value,
        NetworkAccess::start(
            network(), std::move(request), this,
            [this, id](Completion c) { on_completed(id, std::move(c)); },
            [this](std::uint64_t bytes) { on_received(bytes); }));
    tell_queued();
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

  // ---- events ---------------------------------------------------------------

  /// Queues an event; the loop hands it to the machine (never re-entrant).
  /// `completed`: the exchange whose gate place frees once the machine has
  /// seen the event (so a 429's cool-down reaches the gate before the
  /// next exchange to that origin is admitted), and whose body is dropped
  /// unless the machine asked to parse it.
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
    while (not events_.empty() and not finished_) {
      Queued q = std::move(events_.front());
      events_.pop_front();
      auto steps =
          machine_->on(std::move(q.event), NetworkAccess::now(network()),
                       NetworkAccess::jitter(network()));
      perform_all(steps);
      if (q.completed) {
        // A body the machine did not parse (a retry, a 304, an absent
        // file) is not kept.
        bodies_.erase(q.completed->value);
        if (not finished_) {
          NetworkAccess::release(network(), this->id(), *q.completed);
        }
      }
    }
    tell_queued();
  }

  /// Whether nothing can come until the gate lets an exchange through
  /// (Progress::queued). An event still to be handled is something to come.
  [[nodiscard]] bool queued_at_gate() const noexcept {
    return not pending_.empty() and exchanges_.empty() and events_.empty() and
           stops_.empty() and not merge_stop_;
  }

  /// Publishes a change of queued_at_gate(), once the units are known.
  void tell_queued() {
    const std::optional<fetch::Progress> latest = progress_->latest();
    if (finished_ or not latest or latest->queued == queued_at_gate()) {
      return;
    }
    fetch::Progress now = *latest;
    now.queued = queued_at_gate();
    progress_->publish(now);
  }

  /// Body bytes arrived on one of the exchanges: published once per
  /// received_bytes_step crossed, so a large body costs a few hundred
  /// deliveries, not one per read.
  void on_received(std::uint64_t bytes) {
    const std::uint64_t before = received_bytes_ / received_bytes_step;
    received_bytes_ += bytes;
    if (received_bytes_ / received_bytes_step != before) {
      const fetch::Progress units =
          progress_->latest().value_or(fetch::Progress{.done = 0, .total = 0});
      progress_->publish(fetch::Progress{.done = units.done,
                                         .total = units.total,
                                         .received_bytes = received_bytes_,
                                         .queued = false});
    }
  }

  void on_completed(fetch::ExchangeId id, Completion c) {
    exchanges_.erase(id.value);
    const fetch::Outcome outcome = outcome_of(c);
    if (auto* answered = std::get_if<Answered>(&c)) {
      bodies_.insert_or_assign(id.value, std::move(*answered));
    }
    post(fetch::event::Completed{.id = id, .outcome = outcome}, id);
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
    QTimer::singleShot(wait.delay, this, [this, timer = wait.id] {
      post(fetch::event::WaitElapsed{.id = timer});
    });
  }

  void perform(fetch::CoolDown& cool) {
    NetworkAccess::cool_down(network(), cool.origin, cool.for_);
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
      post(fetch::event::Parsed<Parsed>{.id = id,
                                        .parsed = providers::take_finished(f)});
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
  void perform(const fetch::Progress& progress) {
    progress_->publish(fetch::Progress{.done = progress.done,
                                       .total = progress.total,
                                       .received_bytes = received_bytes_,
                                       .queued = queued_at_gate()});
  }

  template <class V>
  void perform(fetch::Finish<V>& finish) {
    finished_ = true;
    if (finish.result and store_ and cache_copy_ and
        complete(finish.result->trail)) {
      store_->insert(Cached<Value>{.value = std::move(cache_copy_),
                                   .trail = finish.result->trail});
    }
    cache_copy_.reset();
    Result result =
        std::move(finish.result).transform([this](fetch::Fetched<V> f) {
          return fetch::Fetched<Out>{.value = project_(std::move(f.value)),
                                     .trail = std::move(f.trail)};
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
  QPromise<Result> promise_;
  QFutureWatcher<Result> watcher_;
  std::shared_ptr<ProgressFeed> progress_ = std::make_shared<ProgressFeed>();
  /// The body bytes received over every exchange (Progress::received_bytes).
  std::uint64_t received_bytes_ = 0;
  /// How often received bytes are published on their own: every 64 KiB.
  static constexpr std::uint64_t received_bytes_step = std::uint64_t{1} << 16;
  struct Queued {
    Event event;
    std::optional<fetch::ExchangeId> completed;
  };

  std::optional<typename Plan::Machine> machine_;
  std::deque<Queued> events_;
  bool drain_posted_ = false;
  bool finished_ = false;
  /// Requests waiting for the gate, by exchange id.
  std::map<std::uint32_t, HttpRequest> pending_;
  /// Exchanges in flight; destroying one aborts it.
  std::map<std::uint32_t, Exchange> exchanges_;
  /// Responses until their event is handled (and parsed, if asked).
  std::map<std::uint32_t, Answered> bodies_;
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
    typename Job<Plan, Out>::Store store = std::nullopt) {
  assert_on_network_thread(network);
  auto job = std::make_unique<Job<Plan, Out>>(
      network, NetworkAccess::next_job_id(network), std::move(project),
      std::move(store));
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
[[nodiscard]] Head<Result<Out>> from_cache(Network& network, Cached<V> hit,
                                           F project) {
  QPromise<Result<Out>> promise;
  promise.start();
  QFuture<Result<Out>> future = promise.future();
  std::ignore =
      QtConcurrent::run(
          [hit = std::move(hit), project = std::move(project),
           wanted = future]() noexcept -> std::optional<Result<Out>> {
            if (wanted.isCanceled()) {
              return std::nullopt;
            }
            auto copy = guarded_fetch<fetch::Fetched<Out>>([&] {
              return fetch::Fetched<Out>{.value = project(V{*hit.value}),
                                         .trail = hit.trail};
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
