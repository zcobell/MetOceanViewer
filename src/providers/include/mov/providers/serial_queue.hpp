// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// One task at a time, in order, on a thread of the queue's own
// (docs/gui-design.md §3.4): netCDF-C is not thread-safe, and settings
// writes must not overtake one another. The app's netCDF and settings
// queues and the CLI's writer are SerialQueues.

#include <QFuture>
#include <QPromise>
#include <QRunnable>
#include <QString>
#include <QThread>
#include <QThreadPool>
#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

#include "mov/core/stop_token.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/providers/detail/promise.hpp"

namespace mov::providers {

class SerialQueue;

namespace detail {

/// A queued task, its type erased (SerialQueue's).
class SerialTask {
 public:
  SerialTask() = default;
  SerialTask(const SerialTask&) = delete;
  SerialTask& operator=(const SerialTask&) = delete;
  SerialTask(SerialTask&&) = delete;
  SerialTask& operator=(SerialTask&&) = delete;
  virtual ~SerialTask() = default;

  /// Runs the task unless its future was cancelled, and keeps its value
  /// (on the queue's thread).
  virtual void run() noexcept = 0;
  /// After run(): stores the value unless the future was cancelled, then
  /// finishes it; its continuations run or are queued here.
  virtual void finish() noexcept = 0;
  /// Cancels and finishes the future of a task that will not run.
  virtual void drop() noexcept = 0;
};

}  // namespace detail

/// Stops one posted task: cancel() takes it out of the queue at once (its
/// future finishes cancelled, without waiting for the queue's thread) or,
/// when it is running, cancels its future, which the task sees at its next
/// StopToken poll. A task that has finished is not touched, and neither is
/// any other task. Any thread; a no-op once the queue is gone. A default
/// TaskStop stops nothing.
class TaskStop {
 public:
  TaskStop() noexcept = default;
  void cancel() const;
  /// cancel() for a task that has not started, and nothing for one that has:
  /// for a caller that must know what a running task did, which a cancelled
  /// future does not tell. Whether it took the task out.
  // NOLINTNEXTLINE(modernize-use-nodiscard): the answer may not matter
  bool drop_if_queued() const;

 private:
  friend class SerialQueue;
  struct Core;
  /// Takes the task out of the queue; for one that runs, cancels its future if
  /// `running_too`. Whether it took it out.
  // NOLINTNEXTLINE(modernize-use-nodiscard): cancel() has no use for it
  bool stop(bool running_too) const;
  TaskStop(std::weak_ptr<Core> core, std::uint64_t id) noexcept
      : core_{std::move(core)}, id_{id} {}

  std::weak_ptr<Core> core_;
  std::uint64_t id_{0};
};

/// A posted task: its future and its stop. The future is a pool future,
/// not a Head (chain.hpp): consume it with then(context, f) or
/// then(QtFuture::Launch::Async, f), and stop the task with `stop` only,
/// never through a chain.
template <class T>
struct Posted {
  QFuture<T> result;
  TaskStop stop;
};

/// Runs the tasks posted to it one at a time on its own thread: `high`
/// tasks before `normal` ones, each kind in the order posted (a high task
/// goes after the high tasks already queued). Each task gets a future of
/// its own, finished on the queue's thread, and a TaskStop.
///
/// Only the owner stops work: a TaskStop, clear(), cancel_all()
/// and, by choosing OnDestroy::cancel, its destruction. Otherwise the queue
/// cancels only a task posted while it is being destroyed.
///
/// Threads:
/// - post(), clear(), cancel_all() and a TaskStop's calls may be made
///   from any thread, a task's included.
/// - The queue's thread lives as long as the queue. Qt does not report a
///   failure to start it (an OS limit): the queue then never runs a task,
///   and its destructor waits for ever (as the global pool would).
/// - The destructor joins that thread, so it must not run on it (a task
///   that destroys its own queue ends the process: qFatal). A pool stage
///   or a continuation without a context that may outlive the owner must
///   not capture a SerialQueue&.
///
/// Destruction: post() from then on returns a future already cancelled and
/// finished; OnDestroy::drain runs every task still queued, then joins
/// (the settings writer: the last write must land); OnDestroy::cancel
/// cancels them all first (cancel_all(); the netCDF reads).
///
/// What still ends the process: a task's continuation that throws or
/// allocates past memory while Qt dispatches it from finish(), and Qt's
/// result store failing to allocate (detail::add_result_or_die).
class SerialQueue {
 public:
  enum class Priority : std::uint8_t {
    normal,
    high,  ///< ahead of every normal task (file detection)
  };
  /// What the destructor does with the tasks still queued.
  enum class OnDestroy : std::uint8_t { drain, cancel };

  /// `thread_name` names the queue's thread (a debugger tells the netCDF
  /// queue from the settings writer by it).
  SerialQueue(OnDestroy on_destroy, const QString& thread_name);
  SerialQueue(const SerialQueue&) = delete;
  SerialQueue& operator=(const SerialQueue&) = delete;
  SerialQueue(SerialQueue&&) = delete;
  SerialQueue& operator=(SerialQueue&&) = delete;
  ~SerialQueue();

  /// Queues `task`, which is called once on the queue's thread with a
  /// StopToken that reports whether the task's future was cancelled. The
  /// future finishes with the task's value, or cancelled with none when
  /// the task was stopped before or while it ran, or posted while the
  /// queue is being destroyed. `task` must not throw: wrap it with
  /// run_guarded() below. The token and the task's state are made here, on
  /// the caller's thread; post() throws only std::bad_alloc, and then
  /// queues nothing.
  template <class F>
    requires std::is_nothrow_invocable_v<F&, core::StopToken> and
             (not std::is_reference_v<
                 std::invoke_result_t<F&, core::StopToken>>)
  [[nodiscard]] Posted<std::invoke_result_t<F&, core::StopToken>> post(
      Priority priority, F task) {
    using T = std::invoke_result_t<F&, core::StopToken>;
    static_assert(std::is_void_v<T> or std::is_nothrow_move_constructible_v<T>,
                  "a task's value moves without throwing");
    auto job = std::make_unique<TaskOf<T, F>>(std::move(task));
    QFuture<T> future = job->future();
    const std::uint64_t id =
        enqueue(priority, QFuture<void>{future}, std::move(job));
    return Posted<T>{.result = std::move(future), .stop = stop_of(id)};
  }

  /// Cancels and finishes the future of every task not yet running, so
  /// each reports cancelled, and drops the tasks unrun. The running task
  /// goes on; a task posted afterwards runs.
  void clear();

  /// clear(), and cancels the running task too, in one step: no task
  /// posted before the call runs to completion uncancelled.
  void cancel_all();

 private:
  template <class T, class F>
  class TaskOf;

  [[nodiscard]] std::uint64_t enqueue(Priority priority, QFuture<void> future,
                                      std::unique_ptr<detail::SerialTask> task);
  [[nodiscard]] TaskStop stop_of(std::uint64_t id) const noexcept {
    return TaskStop{core_, id};
  }
  /// The worker: runs tasks until none is queued.
  static void drain(TaskStop::Core& core) noexcept;

  /// The queue's state, shared with the TaskStops (which may outlive it).
  std::shared_ptr<TaskStop::Core> core_;
  OnDestroy on_destroy_;
  /// The worker, made once: starting it allocates nothing of ours.
  std::unique_ptr<QRunnable> worker_;
  /// Last member, destroyed first: its destructor waits for the worker,
  /// which drains the deque, before the worker and the state go.
  QThreadPool pool_;
};

template <class T, class F>
class SerialQueue::TaskOf final : public detail::SerialTask {
 public:
  explicit TaskOf(F task)
      : task_{std::move(task)},
        stop_{[future = QFuture<void>{promise_.future()}] {
          return future.isCanceled();
        }} {}

  [[nodiscard]] QFuture<T> future() { return promise_.future(); }

  void run() noexcept override {
    promise_.start();
    if (promise_.isCanceled()) {
      return;
    }
    if constexpr (std::is_void_v<T>) {
      task_(std::move(stop_));
    } else {
      value_.emplace(task_(std::move(stop_)));
    }
  }

  void finish() noexcept override {
    if constexpr (not std::is_void_v<T>) {
      // A result is added only to a future still wanted; a stop that came
      // while the task ran leaves it cancelled, with none.
      if (value_ and not promise_.isCanceled()) {
        detail::add_result_or_die(promise_, *std::move(value_));
      }
    }
    promise_.finish();
  }

  void drop() noexcept override {
    promise_.future().cancel();
    promise_.finish();
  }

 private:
  QPromise<T> promise_;
  F task_;
  core::StopToken stop_;
  std::conditional_t<std::is_void_v<T>, std::monostate, std::optional<T>>
      value_{};
};

/// Posts `task` (called with the StopToken) to `queue` through
/// fetch::guarded(): a throw becomes on_throw's value, so the future always
/// finishes with a value unless the task is stopped.
template <class Task, class OnThrow>
  requires std::is_invocable_v<Task&, core::StopToken> and
           std::is_nothrow_invocable_r_v<
               std::invoke_result_t<Task&, core::StopToken>, OnThrow&,
               fetch::Thrown>
[[nodiscard]] Posted<std::invoke_result_t<Task&, core::StopToken>> run_guarded(
    SerialQueue& queue, SerialQueue::Priority priority, Task task,
    OnThrow on_throw) {
  return queue.post(priority,
                    // guarded() turns a throw into a value.
                    // NOLINTNEXTLINE(bugprone-exception-escape)
                    [task = std::move(task), on_throw = std::move(on_throw)](
                        core::StopToken stop) mutable noexcept {
                      auto call = [&] { return task(std::move(stop)); };
                      return fetch::guarded(call, on_throw);
                    });
}

}  // namespace mov::providers
