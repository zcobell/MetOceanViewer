// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The process's keychain thread (docs/gui-design.md §4.12): a QThread with
// its own event loop, on which SecretStore runs every keychain job and the
// plain-text fallback's file I/O, one task at a time and in the order
// posted, so that neither blocks the GUI thread. On Windows and Linux a
// keychain call can block the thread that makes it (§4.12).
//
// One per process, not one per SecretStore: QtKeychain queues its jobs in a
// process-wide singleton (QKeychain::JobExecutor) that lives on the thread of
// the first job and is never moved or deleted. A second keychain thread would
// leave it on a finished thread, whose queued "job finished" events are never
// delivered, so every job after the first would wait for ever.
//
// It starts on the first post. When the QCoreApplication is destroyed (a
// post routine) it stops:
//   1. post() refuses from then on;
//   2. the tasks queued run on, in order, until the queue is empty or the
//      drain bound (2 s) has passed; the loop then quits;
//   3. the routine waits for the thread at most the join bound (2 s) more.
//      A thread still running then is inside a keychain call that blocks
//      (Linux: connecting to the session bus and two 25 s D-Bus pings, so
//      more than 50 s; Windows: the credential service). It is left
//      running, never destroyed, with a warning in the log, and told to
//      quit: it ends when the call returns, running nothing more;
//   4. every task not finished is abandoned: its future finishes cancelled,
//      and a late answer is dropped. A write abandoned this way may still
//      have reached the keychain, or not.
// So quitting waits at most 4 s for the keychain. If the QCoreApplication is
// never destroyed, the thread is left running at exit, not destroyed.

#include <QObject>
#include <chrono>
#include <functional>
#include <memory>

namespace mov::app::detail {

/// A unit of keychain work: one job and the handling of its answer.
class KeychainTask {
 public:
  KeychainTask() = default;
  KeychainTask(const KeychainTask&) = delete;
  KeychainTask& operator=(const KeychainTask&) = delete;
  KeychainTask(KeychainTask&&) = delete;
  KeychainTask& operator=(KeychainTask&&) = delete;
  virtual ~KeychainTask() = default;

  /// On the keychain thread, once, when every task posted before it is
  /// over. `host` lives on that thread: the parent of the jobs the task
  /// starts and the context of their connections. The task calls `next`,
  /// on the keychain thread, when its work is over (its answer handled, or
  /// never started); the queue then starts the next task. A later call of
  /// `next` does nothing.
  virtual void start(QObject& host, std::function<void()> next) noexcept = 0;

  /// Any thread: the queue drops the task (the application is going). Its
  /// future finishes cancelled; a later answer is dropped.
  virtual void abandon() noexcept = 0;
};

/// Queues `task` for the keychain thread and returns true. Returns false,
/// leaving `task` alone, when there is no QCoreApplication or its
/// destruction has begun to stop the thread. Any thread.
[[nodiscard]] bool post_to_keychain_thread(std::shared_ptr<KeychainTask> task);

/// Whether the caller runs on the keychain thread.
[[nodiscard]] bool on_keychain_thread() noexcept;

/// Whether the stop left the thread running (step 3) and it still runs.
/// Any thread; for tests and the log.
[[nodiscard]] bool keychain_thread_left_running() noexcept;

/// Test hook: the drain and join bounds of the stop (2 s each). Call before
/// the first post.
void set_keychain_stop_bounds(std::chrono::milliseconds drain,
                              std::chrono::milliseconds join) noexcept;

}  // namespace mov::app::detail
