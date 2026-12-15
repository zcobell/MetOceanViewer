// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// How an owner stops a fetch it keeps (docs/providers-design.md §6.4,
// docs/gui-design.md §3.4 rule 2).

#include <QFuture>

namespace mov::providers {

/// Cancels `chain` unless it has finished, and lets it go.
///
/// `chain` is the future a GUI-thread stage returned, `head.then(context,
/// f)`, attached directly to a head that finishes on the same thread (a
/// provider fetch, CatalogRefresh::build). Its cancelChain() reaches the
/// head and the job behind it.
///
/// A finished chain is never cancelled. Under Qt 6.11.3 a continuation
/// attached to a head that had already finished keeps a pointer to the
/// head (QFutureInterfaceBasePrivate::nonConcludedParent) after the head
/// is released, and cancelChain() then locks a mutex in freed memory and
/// hangs (QTBUG-151272, fixed for Qt 6.12). Such a continuation runs inside
/// then() when its context is on the calling thread, so it is finished, and
/// skipping finished chains never walks the stale pointer. §6.4 has the
/// mechanism and the reproduction.
///
/// Whether the chain is unfinished is isFinished() alone. QFuture::isValid()
/// is not "holds a future": it is false for a continuation that has not
/// started, the very chain to cancel (the CLI's first version tested it,
/// and so never cancelled a pending fetch). An empty QFuture<void>{} is
/// finished (and cancelled), so it is left alone.
inline void cancel_unfinished(QFuture<void>& chain) {
  if (not chain.isFinished()) {
    chain.cancelChain();
  }
  chain = QFuture<void>{};
}

}  // namespace mov::providers
