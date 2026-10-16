// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// One fetch on the Network's thread (docs/providers-design.md §6.3): a job
// runs fetch's sans-IO machine (one stage or Then's two), performs its
// steps and feeds back what happened. Private to the providers.
//
// - Steps run from a queue, never re-entrantly: an event (a completion, a
//   timer, a parse) is posted to the job and handled when the loop next
//   runs it, so no call into the machine happens inside another.
// - One QPromise per job. The job adds the result before finish() unless
//   the promise was cancelled (a finished promise without a result crashes
//   its continuation, §1.5).
// - Cancellation: cancelChain() on the caller's future cancels the promise;
//   a QFutureWatcher turns that into event::Cancel. A parse or merge task
//   stops through its StopToken (its own flag, or the promise cancelled or
//   finished).
// - Parses and the merge run on the global pool with values moved in and
//   out (the body, the target, the parts); their continuations come back
//   to this job (QFuture::then with the job as context), which Qt cancels
//   if the job is gone.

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
#include <exception>
#include <expected>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <string_view>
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
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/transport.hpp"
#include "result_cache.hpp"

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
                                      QObject* receiver, Transport::Done done);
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
    out.deadline = o.deadline;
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

/// A parse that threw (only bad_alloc can): the parse fails as too large.
[[nodiscard]] fetch::Error task_failure(const std::exception& e);

/// One fetch of `Plan` (fetch::OneStage or TwoStages) whose value the
/// finisher turns into `Out` (the provider's value; it also fills the
/// cache).
template <class Plan, class Out>
class Job final : public JobBase {
 public:
  using Result = providers::Result<Out>;
  using Raw = providers::Result<typename Plan::Value>;
  using Finisher = std::function<Result(Raw)>;

  Job(Network& network, fetch::JobId id, Finisher finish)
      : JobBase{network, id}, finish_{std::move(finish)} {
    QObject::connect(&watcher_, &QFutureWatcher<Result>::canceled, this,
                     [this] { post(fetch::event::Cancel{}); });
  }
  Job(const Job&) = delete;
  Job& operator=(const Job&) = delete;
  Job(Job&&) = delete;
  Job& operator=(Job&&) = delete;
  ~Job() override { stop_tasks(); }

  [[nodiscard]] QFuture<Result> future() { return promise_.future(); }

  /// Starts the machine and performs its first steps.
  void begin(typename Plan::Request request, fetch::Options options) {
    promise_.start();
    watcher_.setFuture(promise_.future());
    auto started =
        Plan::start(std::move(request), options, NetworkAccess::now(network()));
    machine_.emplace(std::move(started.machine));
    perform_all(started.steps);
  }

  void admitted(fetch::ExchangeId id) override {
    const auto it = pending_.find(id.value);
    if (it == pending_.end()) {
      return;
    }
    HttpRequest request = std::move(it->second);
    pending_.erase(it);
    exchanges_.emplace(id.value,
                       NetworkAccess::start(network(), std::move(request), this,
                                            [this, id](Completion c) {
                                              on_completed(id, std::move(c));
                                            }));
  }

  void shut_down() noexcept override {
    exchanges_.clear();
    pending_.clear();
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
  using Step = typename Plan::Step;

  // ---- events ---------------------------------------------------------------

  /// Queues an event; the loop hands it to the machine (never re-entrant).
  /// `release`: the exchange whose gate place frees once the machine has
  /// seen the event (so a 429's cool-down reaches the gate before the
  /// next exchange to that origin is admitted).
  void post(Event e, std::optional<fetch::ExchangeId> release = std::nullopt) {
    if (finished_) {
      return;
    }
    events_.push_back(Queued{.event = std::move(e), .release = release});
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
      if (q.release and not finished_) {
        NetworkAccess::release(network(), this->id(), *q.release);
      }
    }
  }

  void on_completed(fetch::ExchangeId id, Completion c) {
    exchanges_.erase(id.value);
    const fetch::Outcome outcome = c.outcome;
    if (std::holds_alternative<fetch::Response>(outcome)) {
      bodies_.insert_or_assign(id.value, std::move(c));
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
      std::visit([this](auto& s) { perform(s); }, step);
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
    using ParseResult = fetch::ParseResult<Parsed>;
    const auto body = bodies_.find(parse.id.value);
    if (body == bodies_.end()) {
      return;  // unreachable: a Parse follows the Completed that stored it
    }
    Completion completion = std::move(body->second);
    bodies_.erase(body);
    auto stop = std::make_shared<std::atomic<bool>>(false);
    stops_.insert_or_assign(parse.id.value, stop);
    QtConcurrent::run([target = parse.target,
                       completion = std::move(completion),
                       token = stop_token(stop)]() -> ParseResult {
      const auto view = [](const QByteArray& b) {
        return std::string_view{b.constData(),
                                static_cast<std::size_t>(b.size())};
      };
      try {
        return S::parse(
            target,
            fetch::Body{.text = view(completion.body),
                        .content_type = view(completion.content_type),
                        .etag = view(completion.etag)},
            io::ReadContext{.limits = {}, .stop = token});
      } catch (const std::exception& e) {
        return std::unexpected{task_failure(e)};
      }
    }).then(this, [this, id = parse.id](ParseResult r) {
      stops_.erase(id.value);
      post(fetch::event::Parsed<Parsed>{.id = id, .parsed = std::move(r)});
    });
  }

  template <class P>
  void perform(fetch::Merge<P>& merge) {
    using S = fetch::SpecByPart<P, Specs>;
    using Merged = std::expected<io::Read<typename S::Value>, fetch::Error>;
    QtConcurrent::run([parts =
                           std::move(merge.in_plan_order)]() mutable -> Merged {
      try {
        return S::merge(std::move(parts));
      } catch (const std::exception& e) {
        return std::unexpected{task_failure(e)};
      }
    }).then(this, [this](Merged m) {
      post(fetch::event::Merged<typename S::Value>{.value = std::move(m)});
    });
  }

  void perform(fetch::Abort& abort) {
    for (const fetch::ExchangeId id : abort.exchanges) {
      exchanges_.erase(id.value);  // its destructor aborts it
      pending_.erase(id.value);    // or it never started
      NetworkAccess::release(network(), this->id(), id);
    }
    for (const fetch::ExchangeId id : abort.parses) {
      if (const auto it = stops_.find(id.value); it != stops_.end()) {
        it->second->store(true);
      }
    }
  }

  void perform(fetch::Progress& progress) {
    const auto clamp = [](std::uint32_t v) {
      return static_cast<int>(
          std::min<std::uint32_t>(v, std::numeric_limits<int>::max()));
    };
    promise_.setProgressRange(0, clamp(progress.total));
    promise_.setProgressValue(clamp(progress.done));
  }

  template <class V>
  void perform(fetch::Finish<V>& finish) {
    finished_ = true;
    Result result = finish_(std::move(finish.result));
    // A finished promise without a result crashes its continuation (§1.5):
    // the result goes in unless the caller cancelled, which cancels the
    // continuations too.
    if (not promise_.isCanceled()) {
      promise_.addResult(std::move(result));
    }
    promise_.finish();
    exchanges_.clear();
    pending_.clear();
    stop_tasks();
    NetworkAccess::retire(network(), this->id());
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
  }

  Finisher finish_;
  QPromise<Result> promise_;
  QFutureWatcher<Result> watcher_;
  struct Queued {
    Event event;
    std::optional<fetch::ExchangeId> release;
  };

  std::optional<typename Plan::Machine> machine_;
  std::deque<Queued> events_;
  bool drain_posted_ = false;
  bool finished_ = false;
  /// Requests waiting for the gate, by exchange id.
  std::map<std::uint32_t, HttpRequest> pending_;
  /// Exchanges in flight; destroying one aborts it.
  std::map<std::uint32_t, Exchange> exchanges_;
  /// Bodies of accepted responses until their Parse.
  std::map<std::uint32_t, Completion> bodies_;
  /// Stop flags of the parses in flight.
  std::map<std::uint32_t, std::shared_ptr<std::atomic<bool>>> stops_;
};

/// Starts a job of `Plan` on the Network's thread and returns its future.
template <class Plan, class Out>
[[nodiscard]] QFuture<Result<Out>> start_job(
    Network& network, typename Plan::Request request,
    const FetchOptions& options, typename Job<Plan, Out>::Finisher finish) {
  Q_ASSERT_X(QThread::currentThread() == network.thread(), "fetch",
             "a provider fetches on its Network's thread");
  auto job = std::make_unique<Job<Plan, Out>>(
      network, NetworkAccess::next_job_id(network), std::move(finish));
  Job<Plan, Out>& ref = *job;
  QFuture<Result<Out>> future = ref.future();
  NetworkAccess::add(network, std::move(job));
  ref.begin(std::move(request), NetworkAccess::options(network, options));
  return future;
}

/// The value of a fetch mapped, its trail kept.
template <class A, class F>
[[nodiscard]] auto map_value(fetch::Fetched<A> fetched, F f)
    -> fetch::Fetched<std::invoke_result_t<F, A&&>> {
  return {.value = f(std::move(fetched.value)),
          .trail = std::move(fetched.trail)};
}

}  // namespace mov::providers::detail
