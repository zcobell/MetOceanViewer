// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/serial_queue.hpp"

#include <QFuture>
#include <QRunnable>
#include <QString>
#include <QThread>
#include <QtGlobal>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

namespace mov::providers {

/// A queued task and how to reach it.
struct QueuedTask {
  SerialQueue::Priority priority = SerialQueue::Priority::normal;
  std::uint64_t id = 0;
  /// The task's future, kept to cancel it while it runs.
  QFuture<void> future;
  std::unique_ptr<detail::SerialTask> task;
};

struct TaskStop::Core {
  std::mutex mutex;
  std::deque<QueuedTask> queued;
  /// The running task, from before it starts until before its future
  /// finishes, so a stop never lands on a finished future.
  struct Running {
    std::uint64_t id;
    QFuture<void> future;
  };
  std::optional<Running> running;
  /// Whether the worker is on the pool (it clears this when the deque is
  /// empty, under the mutex).
  bool draining = false;
  /// Set first thing in the destructor: post() then queues nothing.
  bool closing = false;
  std::uint64_t next_id = 1;
  /// The queue's thread, once it has run a task (the destructor checks it
  /// is not the caller's).
  std::atomic<const QThread*> thread{nullptr};
};

namespace {

/// Drops `tasks` (cancels and finishes each future), outside the lock:
/// finishing a future may run a continuation here, and that may post.
void drop_all(std::deque<QueuedTask>& tasks) noexcept {
  for (QueuedTask& t : tasks) {
    t.task->drop();
  }
}

}  // namespace

void TaskStop::cancel() const { stop(true); }

bool TaskStop::drop_if_queued() const { return stop(false); }

bool TaskStop::stop(bool running_too) const {
  const std::shared_ptr<Core> core = core_.lock();
  if (not core) {
    return false;
  }
  std::optional<QueuedTask> dropped;
  {
    const std::scoped_lock lock{core->mutex};
    const auto it = std::ranges::find(core->queued, id_, &QueuedTask::id);
    if (it != core->queued.end()) {
      dropped.emplace(std::move(*it));
      core->queued.erase(it);
    } else if (running_too and core->running and core->running->id == id_) {
      core->running->future.cancel();
    }
  }
  if (dropped) {
    dropped->task->drop();
  }
  return dropped.has_value();
}

SerialQueue::SerialQueue(OnDestroy on_destroy, const QString& thread_name)
    : core_{std::make_shared<TaskStop::Core>()},
      on_destroy_{on_destroy},
      worker_{QRunnable::create([core = core_.get()] { drain(*core); })} {
  worker_->setAutoDelete(false);
  pool_.setMaxThreadCount(1);
  // One thread for the queue's life: it keeps its name, and a task never
  // waits for a new one.
  pool_.setExpiryTimeout(-1);
  pool_.setObjectName(thread_name);
}

SerialQueue::~SerialQueue() {
  if (core_->thread.load() == QThread::currentThread()) {
    qFatal(
        "SerialQueue: destroyed on its own thread (it would wait for "
        "itself)");
  }
  {
    const std::scoped_lock lock{core_->mutex};
    core_->closing = true;
  }
  if (on_destroy_ == OnDestroy::cancel) {
    cancel_all();
  }
  // pool_ goes next (the last member): ~QThreadPool waits for the worker,
  // which runs whatever is still queued.
}

std::uint64_t SerialQueue::enqueue(Priority priority, QFuture<void> future,
                                   std::unique_ptr<detail::SerialTask> task) {
  bool start_worker = false;
  std::uint64_t id = 0;
  std::unique_ptr<detail::SerialTask> refused;
  {
    const std::scoped_lock lock{core_->mutex};
    id = core_->next_id++;
    if (core_->closing) {
      refused = std::move(task);
    } else {
      // A high task goes after the high tasks already queued, before the
      // first normal one.
      const auto at = priority == Priority::high
                          ? std::ranges::find(core_->queued, Priority::normal,
                                              &QueuedTask::priority)
                          : core_->queued.end();
      core_->queued.insert(at, QueuedTask{.priority = priority,
                                          .id = id,
                                          .future = std::move(future),
                                          .task = std::move(task)});
      start_worker = not std::exchange(core_->draining, true);
    }
  }
  if (refused) {
    // Posted while the queue is being destroyed: it never runs.
    refused->drop();
    return id;
  }
  if (start_worker) {
    try {
      pool_.start(worker_.get());
    } catch (...) {
      // The pool could not queue the worker (out of memory). Failing the
      // post would strand the tasks queued meanwhile, and dropping them
      // would be the queue cancelling on its own: end loudly instead.
      qFatal("SerialQueue: could not start its worker (out of memory)");
    }
  }
  return id;
}

void SerialQueue::drain(TaskStop::Core& core) noexcept {
  core.thread.store(QThread::currentThread());
  for (;;) {
    std::optional<QueuedTask> next;
    {
      const std::scoped_lock lock{core.mutex};
      if (core.queued.empty()) {
        core.draining = false;
        return;
      }
      next.emplace(std::move(core.queued.front()));
      core.queued.pop_front();
      core.running.emplace(
          TaskStop::Core::Running{.id = next->id, .future = next->future});
    }
    // Outside the lock: a task may post to this queue, and so may a
    // continuation without a context, which runs inside finish().
    next->task->run();
    {
      const std::scoped_lock lock{core.mutex};
      core.running.reset();
    }
    next->task->finish();
  }
}

void SerialQueue::clear() {
  std::deque<QueuedTask> dropped;
  {
    const std::scoped_lock lock{core_->mutex};
    dropped.swap(core_->queued);
  }
  drop_all(dropped);
}

void SerialQueue::cancel_all() {
  std::deque<QueuedTask> dropped;
  {
    const std::scoped_lock lock{core_->mutex};
    dropped.swap(core_->queued);
    if (core_->running) {
      // cancel() runs no continuation: it marks the future cancelled and
      // posts to its watchers.
      core_->running->future.cancel();
    }
  }
  drop_all(dropped);
}

}  // namespace mov::providers
