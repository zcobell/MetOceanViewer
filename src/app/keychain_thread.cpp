// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/detail/keychain_thread.hpp"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QThread>
#include <QTimer>
#include <QtCore/QtGlobal>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace mov::app::detail {

namespace {

using std::chrono::milliseconds;

// The tasks, in order: the one whose work runs and those waiting.
struct Queue {
  std::mutex mutex;
  std::shared_ptr<KeychainTask> current;              // guarded by mutex
  std::deque<std::shared_ptr<KeychainTask>> waiting;  // guarded by mutex
  bool quitting = false;                              // guarded by mutex
};

// The thread, the object that lives on it, and the queue. The members go in
// reverse order: the host (and the jobs it parents) while the QThread object
// still exists, then the thread, which is not running by then (the stop
// joins it or leaks the whole object).
struct KeychainThread {
  KeychainThread() {
    thread.setObjectName(QStringLiteral("keychain"));
    host->moveToThread(&thread);
  }

  QThread thread;
  std::unique_ptr<QObject> host = std::make_unique<QObject>();
  std::shared_ptr<Queue> queue = std::make_shared<Queue>();
};

struct Registry {
  // A thread still running at exit (no QCoreApplication was destroyed) is
  // left running, not destroyed: ~QThread on a running thread aborts.
  Registry() = default;
  Registry(const Registry&) = delete;
  Registry& operator=(const Registry&) = delete;
  Registry(Registry&&) = delete;
  Registry& operator=(Registry&&) = delete;
  ~Registry() { [[maybe_unused]] KeychainThread* left = running.release(); }

  std::mutex mutex;
  std::unique_ptr<KeychainThread> running;  // guarded by mutex
  bool stopped = false;                     // guarded by mutex
  milliseconds drain_bound{2000};           // guarded by mutex
  milliseconds join_bound{2000};            // guarded by mutex
  // The running thread, compared and never dereferenced; null once it has
  // stopped (or been left running).
  std::atomic<const QThread*> thread{nullptr};
  // A thread the stop left running (its object leaked, never destroyed).
  std::atomic<const QThread*> left_running{nullptr};
};

Registry& registry() {
  static Registry instance;
  return instance;
}

void pump(const std::shared_ptr<Queue>& queue, QObject& host);

// Runs pump() from the keychain thread's event loop, after what is queued.
void schedule_pump(const std::shared_ptr<Queue>& queue, QObject& host) {
  QMetaObject::invokeMethod(
      &host, [queue, &host] { pump(queue, host); }, Qt::QueuedConnection);
}

// Starts the next task when none runs; quits the loop once the queue is
// empty while stopping. On the keychain thread.
void pump(const std::shared_ptr<Queue>& queue, QObject& host) {
  std::shared_ptr<KeychainTask> task;
  {
    const std::scoped_lock lock{queue->mutex};
    if (queue->current) {
      return;
    }
    if (queue->waiting.empty()) {
      if (queue->quitting) {
        QThread::currentThread()->quit();
      }
      return;
    }
    task = std::move(queue->waiting.front());
    queue->waiting.pop_front();
    queue->current = task;
  }
  KeychainTask* const started = task.get();
  task->start(host, [queue, &host, started] {
    {
      const std::scoped_lock lock{queue->mutex};
      if (queue->current.get() != started) {
        return;  // a second call
      }
      queue->current.reset();
    }
    schedule_pump(queue, host);
  });
}

// Step 2 of the stop, on the keychain thread: quit once the queue is empty,
// or when the drain bound has passed.
void quit_when_drained(const std::shared_ptr<Queue>& queue, QObject& host,
                       milliseconds drain_bound) {
  {
    const std::scoped_lock lock{queue->mutex};
    queue->quitting = true;
  }
  QTimer::singleShot(drain_bound, &host,
                     [] { QThread::currentThread()->quit(); });
  pump(queue, host);
}

// The post routine: ~QCoreApplication runs it on the main thread, after
// the event loop has returned. Steps 1 to 4 of keychain_thread.hpp.
void stop_keychain_thread() {
  std::unique_ptr<KeychainThread> running;
  milliseconds drain_bound{};
  milliseconds join_bound{};
  {
    const std::scoped_lock lock{registry().mutex};
    registry().stopped = true;
    running = std::move(registry().running);
    drain_bound = registry().drain_bound;
    join_bound = registry().join_bound;
  }
  if (not running) {
    return;
  }
  const std::shared_ptr<Queue> queue = running->queue;
  QObject* const host = running->host.get();
  QMetaObject::invokeMethod(
      host,
      [queue, host, drain_bound] {
        quit_when_drained(queue, *host, drain_bound);
      },
      Qt::QueuedConnection);
  const bool joined = running->thread.wait(  // gate: thread-join
      QDeadlineTimer{drain_bound + join_bound});
  // The tasks of the drain ran on it; none runs from here.
  registry().thread.store(nullptr);
  std::vector<std::shared_ptr<KeychainTask>> unfinished;
  {
    const std::scoped_lock lock{queue->mutex};
    if (queue->current) {
      unfinished.push_back(std::move(queue->current));
    }
    std::ranges::move(queue->waiting, std::back_inserter(unfinished));
    queue->waiting.clear();
  }
  for (const auto& task : unfinished) {
    task->abandon();
  }
  if (not joined) {
    qWarning(
        "keychain: the keychain thread is still inside a keychain call; "
        "it is left running");
    // No event reaches it once the QCoreApplication is gone, so the
    // drain's quit never would: QThread::quit needs none. The loop ends as
    // soon as the call returns.
    running->thread.quit();
    registry().left_running.store(&running->thread);
    [[maybe_unused]] KeychainThread* left = running.release();
  }
}

}  // namespace

bool post_to_keychain_thread(std::shared_ptr<KeychainTask> task) {
  Registry& r = registry();
  const std::scoped_lock lock{r.mutex};
  if (r.stopped or QCoreApplication::instance() == nullptr) {
    return false;
  }
  if (not r.running) {
    r.running = std::make_unique<KeychainThread>();
    r.thread.store(&r.running->thread);
    r.running->thread.start();
    qAddPostRoutine(stop_keychain_thread);
  }
  const std::shared_ptr<Queue>& queue = r.running->queue;
  {
    const std::scoped_lock queue_lock{queue->mutex};
    queue->waiting.push_back(std::move(task));
  }
  // The host outlives every task: the stop destroys it after the join.
  schedule_pump(queue, *r.running->host);
  return true;
}

bool on_keychain_thread() noexcept {
  const QThread* const thread = registry().thread.load();
  return thread != nullptr and QThread::currentThread() == thread;
}

bool keychain_thread_left_running() noexcept {
  const QThread* const left = registry().left_running.load();
  return left != nullptr and left->isRunning();
}

void set_keychain_stop_bounds(milliseconds drain, milliseconds join) noexcept {
  const std::scoped_lock lock{registry().mutex};
  registry().drain_bound = drain;
  registry().join_bound = join;
}

}  // namespace mov::app::detail
