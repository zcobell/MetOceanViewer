// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/detail/keychain_thread.hpp"

#include <QCoreApplication>
#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QThread>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>

namespace mov::app::detail {

namespace {

// The thread and the object that lives on it. Destroyed on the main thread
// after the join: Qt allows deleting an object of another thread once that
// thread processes no events.
struct KeychainThread {
  KeychainThread() {
    thread.setObjectName(QStringLiteral("keychain"));
    host->moveToThread(&thread);
  }
  KeychainThread(const KeychainThread&) = delete;
  KeychainThread& operator=(const KeychainThread&) = delete;
  KeychainThread(KeychainThread&&) = delete;
  KeychainThread& operator=(KeychainThread&&) = delete;
  // The host (and the jobs it parents) go first, while the QThread object
  // still exists.
  ~KeychainThread() { host.reset(); }

  QThread thread;
  std::unique_ptr<QObject> host = std::make_unique<QObject>();
};

struct Registry {
  std::mutex mutex;
  std::unique_ptr<KeychainThread> running;  // guarded by mutex
  bool stopped = false;                     // guarded by mutex
  // The running thread, compared and never dereferenced.
  std::atomic<const QThread*> thread{nullptr};
};

Registry& registry() {
  static Registry instance;
  return instance;
}

// The post routine: ~QCoreApplication runs it on the main thread, before
// the application object's children go. Tasks still queued are dropped
// when the loop quits; the one running finishes before the join returns.
void stop_keychain_thread() {
  std::unique_ptr<KeychainThread> running;
  {
    const std::lock_guard lock{registry().mutex};
    registry().stopped = true;
    running = std::move(registry().running);
  }
  if (not running) {
    return;
  }
  running->thread.quit();
  running->thread.wait();  // gate: thread-join
}

}  // namespace

bool post_to_keychain_thread(std::function<void(QObject& host)> task) {
  Registry& r = registry();
  const std::lock_guard lock{r.mutex};
  if (r.stopped or QCoreApplication::instance() == nullptr) {
    return false;
  }
  if (not r.running) {
    r.running = std::make_unique<KeychainThread>();
    r.thread.store(&r.running->thread);
    r.running->thread.start();
    qAddPostRoutine(stop_keychain_thread);
  }
  // The host outlives every task: the stop destroys it after the join.
  QObject* const host = r.running->host.get();
  return QMetaObject::invokeMethod(
      host, [host, task = std::move(task)] { task(*host); },
      Qt::QueuedConnection);
}

bool on_keychain_thread() noexcept {
  return QThread::currentThread() == registry().thread.load();
}

}  // namespace mov::app::detail
