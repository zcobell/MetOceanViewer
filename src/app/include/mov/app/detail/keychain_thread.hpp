// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The process's keychain thread (docs/gui-design.md §4.12): a QThread with
// its own event loop, on which SecretStore runs every keychain job and the
// plain-text fallback's file I/O, so that neither blocks the GUI thread.
//
// One per process, not one per SecretStore: QtKeychain queues its jobs in a
// process-wide singleton (QKeychain::JobExecutor) that lives on the thread of
// the first job and is never moved or deleted. A second keychain thread would
// leave it on a finished thread, whose queued "job finished" events are never
// delivered, so every job after the first would wait for ever.
//
// It starts on the first post and stops when the QCoreApplication is
// destroyed (a post routine): the routine quits the loop and joins the
// thread. The join waits for a job blocked inside a keychain call (at most
// the D-Bus timeout, 25 s, on Linux); a job that waits asynchronously (a
// wallet waiting to be unlocked) is abandoned, its future finished
// cancelled.

#include <QObject>
#include <functional>

namespace mov::app::detail {

/// Runs `task` once on the keychain thread, from its event loop, and returns
/// true. `task` gets the object that lives on that thread while it runs:
/// the parent of the jobs it starts and the context of their connections.
/// Returns false and destroys `task` unrun when there is no
/// QCoreApplication, or its destruction has stopped the thread; a task
/// queued but not yet run when the thread stops is destroyed unrun too.
/// Any thread. A task must not throw.
bool post_to_keychain_thread(std::function<void(QObject& host)> task);

/// Whether the caller runs on the keychain thread.
[[nodiscard]] bool on_keychain_thread() noexcept;

}  // namespace mov::app::detail
