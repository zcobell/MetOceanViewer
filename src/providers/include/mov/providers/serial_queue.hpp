// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// One task at a time, in order, on a thread of the queue's own
// (docs/gui-design.md §3.4): netCDF-C is not thread-safe, and settings
// writes must not overtake one another. The app's netCDF and settings
// queues and the CLI's writer are SerialQueues.

#include <QFuture>
#include <QPromise>
#include <QThreadPool>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <type_traits>
#include <utility>

#include "mov/core/stop_token.hpp"
#include "mov/providers/guarded.hpp"

namespace mov::providers {

/// Runs the tasks posted to it one at a time on its own thread: `high`
/// tasks first, in the order posted, then `normal` ones, in the order
/// posted. Each task gets a future of its own, finished on the queue's
/// thread; a consumer attaches then(context, f) or
/// then(QtFuture::Launch::Async, f) and never cancels through that chain.
///
/// Only the owner stops work, and only with clear() and stop(): the queue
/// never cancels on its own. Its destructor neither clears nor stops: it
/// runs every task still queued, then joins its thread (the owner clears
/// and stops first when it wants less). post(), clear() and stop() may be
/// called from any thread, a task's included, until destruction begins.
class SerialQueue {
 public:
  enum class Priority : std::uint8_t {
    normal,
    high,  ///< ahead of every normal task (file detection)
  };

  SerialQueue();
  SerialQueue(const SerialQueue&) = delete;
  SerialQueue& operator=(const SerialQueue&) = delete;
  SerialQueue(SerialQueue&&) = delete;
  SerialQueue& operator=(SerialQueue&&) = delete;
  /// Runs every task still queued, then joins the queue's thread.
  ~SerialQueue();

  /// Queues `task`, which is called once on the queue's thread with a
  /// StopToken that reports whether the task's future was cancelled
  /// (stop(), or cancel() on that future). The future finishes with the
  /// task's value, or cancelled with none when the task was cancelled
  /// before or while it ran. `task` must not throw: wrap it with
  /// run_guarded() below. post() itself throws only std::bad_alloc, and
  /// then queues nothing.
  template <class F>
    requires std::is_nothrow_invocable_v<F&, core::StopToken> and
             (not std::is_reference_v<
                 std::invoke_result_t<F&, core::StopToken>>)
  [[nodiscard]] QFuture<std::invoke_result_t<F&, core::StopToken>> post(
      Priority priority, F task) {
    using T = std::invoke_result_t<F&, core::StopToken>;
    auto job = std::make_unique<TaskOf<T, F>>(std::move(task));
    QFuture<T> future = job->future();
    enqueue(Entry{.priority = priority,
                  .future = QFuture<void>{future},
                  .task = std::move(job)});
    return future;
  }

  /// Cancels and finishes the future of every task not yet running, so
  /// each reports cancelled, and drops the tasks unrun. The running task
  /// goes on; a task posted afterwards runs.
  void clear();

  /// Cancels the running task's future; the task sees it at its next
  /// StopToken poll and its future reports cancelled. Nothing queued is
  /// touched, and a task whose future has finished is not cancelled
  /// (unlike cancel() on that future, which can land after it finished).
  void stop();

 private:
  /// A queued task, its type erased.
  class Task {
   public:
    Task() = default;
    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;
    Task(Task&&) = delete;
    Task& operator=(Task&&) = delete;
    virtual ~Task() = default;

    /// Runs the task, unless its future was cancelled, and stores its
    /// value unless the future was cancelled by then (on the queue's
    /// thread).
    virtual void run() noexcept = 0;
    /// Finishes the future after run(); its continuations run or are
    /// queued here.
    virtual void finish() noexcept = 0;
    /// Cancels and finishes the future of a task that will not run.
    virtual void drop() noexcept = 0;
  };

  template <class T, class F>
  class TaskOf;

  struct Entry {
    Priority priority = Priority::normal;
    /// The task's future, kept to cancel it while it runs (stop()).
    QFuture<void> future{};
    std::unique_ptr<Task> task{};
  };

  void enqueue(Entry entry);
  /// The worker: runs tasks until none is queued.
  void drain() noexcept;

  std::mutex mutex_;
  std::deque<Entry> queued_;
  /// The running task's future, from before the task starts until before
  /// its future finishes (stop() cancels it under the mutex, so a stop
  /// never lands on a finished future); none when idle.
  QFuture<void> running_;
  /// Whether a worker is on the pool (it clears this when the deque is
  /// empty, under the mutex).
  bool draining_ = false;
  /// Last member, destroyed first: its destructor waits for the worker,
  /// which drains the deque, before the deque and the mutex go.
  QThreadPool pool_;
};

template <class T, class F>
class SerialQueue::TaskOf final : public Task {
 public:
  explicit TaskOf(F task) : task_{std::move(task)} {}

  [[nodiscard]] QFuture<T> future() const { return promise_.future(); }

  void run() noexcept override {
    promise_.start();
    if (not promise_.isCanceled()) {
      core::StopToken stop{[future = QFuture<void>{promise_.future()}] {
        return future.isCanceled();
      }};
      if constexpr (std::is_void_v<T>) {
        task_(std::move(stop));
      } else {
        T value = task_(std::move(stop));
        // A result is added only to a future still wanted. Storing it may
        // allocate; if that fails the future reports cancelled rather
        // than the thread ending the process.
        try {
          if (not promise_.isCanceled()) {
            promise_.addResult(std::move(value));
          }
        } catch (...) {
          promise_.future().cancel();
        }
      }
    }
  }

  void finish() noexcept override { promise_.finish(); }

  void drop() noexcept override {
    promise_.future().cancel();
    promise_.finish();
  }

 private:
  F task_;
  QPromise<T> promise_;
};

/// Posts `task` (called with the StopToken) to `queue` through guarded():
/// a throw becomes on_throw's value, so the future always finishes with a
/// value unless the task is cancelled.
template <class Task, class OnThrow>
  requires std::is_invocable_v<Task&, core::StopToken> and
           std::is_invocable_r_v<std::invoke_result_t<Task&, core::StopToken>,
                                 OnThrow&, Thrown>
[[nodiscard]] QFuture<std::invoke_result_t<Task&, core::StopToken>> run_guarded(
    SerialQueue& queue, SerialQueue::Priority priority, Task task,
    OnThrow on_throw) {
  return queue.post(priority,
                    [task = std::move(task), on_throw = std::move(on_throw)](
                        core::StopToken stop) mutable noexcept {
                      auto call = [&] { return task(std::move(stop)); };
                      return guarded(call, on_throw);
                    });
}

}  // namespace mov::providers
