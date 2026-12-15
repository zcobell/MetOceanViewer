// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/serial_queue.hpp"

#include <QFuture>
#include <QString>
#include <algorithm>
#include <deque>
#include <mutex>
#include <utility>

namespace mov::providers {

SerialQueue::SerialQueue() {
  pool_.setMaxThreadCount(1);
  pool_.setObjectName(QStringLiteral("mov.serial_queue"));
}

// pool_ goes first (the last member): ~QThreadPool waits for the worker,
// which runs everything still queued. Nothing here cancels.
SerialQueue::~SerialQueue() = default;

void SerialQueue::enqueue(Entry entry) {
  const Task* const posted = entry.task.get();
  bool start_worker = false;
  {
    const std::scoped_lock lock{mutex_};
    // A high task goes after the high tasks already queued, before the
    // first normal one.
    const auto at =
        entry.priority == Priority::high
            ? std::ranges::find_if(
                  queued_,
                  [](const Entry& e) { return e.priority == Priority::normal; })
            : queued_.end();
    queued_.insert(at, std::move(entry));
    start_worker = not std::exchange(draining_, true);
  }
  if (start_worker) {
    try {
      pool_.start([this] { drain(); });
    } catch (...) {
      // No worker started (the runnable's allocation failed): the post
      // fails as a whole, its task unqueued (no worker can have taken
      // it). A task another thread posted meanwhile, seeing a worker
      // pending, stays queued until the next post starts one.
      const std::scoped_lock lock{mutex_};
      std::erase_if(
          queued_, [posted](const Entry& e) { return e.task.get() == posted; });
      draining_ = false;
      throw;
    }
  }
}

void SerialQueue::drain() noexcept {
  for (;;) {
    Entry next;
    {
      const std::scoped_lock lock{mutex_};
      if (queued_.empty()) {
        draining_ = false;
        return;
      }
      next = std::move(queued_.front());
      queued_.pop_front();
      running_ = next.future;
    }
    // Outside the lock: a task may post to this queue, and so may a
    // continuation without a context, which runs inside finish().
    next.task->run();
    {
      const std::scoped_lock lock{mutex_};
      running_ = QFuture<void>{};
    }
    next.task->finish();
  }
}

void SerialQueue::clear() {
  std::deque<Entry> dropped;
  {
    const std::scoped_lock lock{mutex_};
    dropped.swap(queued_);
  }
  // Outside the lock: finishing a future may run a continuation here, and
  // that may post.
  for (Entry& entry : dropped) {
    entry.task->drop();
  }
}

void SerialQueue::stop() {
  // Under the lock, so the worker cannot finish the future in between.
  // cancel() runs no continuation: it marks the chain cancelled and posts
  // to the future's watchers.
  const std::scoped_lock lock{mutex_};
  running_.cancel();
}

}  // namespace mov::providers
