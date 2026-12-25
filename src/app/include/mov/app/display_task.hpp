// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFuture>
#include <QThreadPool>
#include <expected>
#include <utility>

#include "mov/app/displayed.hpp"
#include "mov/fetch/thrown.hpp"

/// A display made and freed off the GUI thread: what Details does for the
/// selected station and CompareFetch for each member.
namespace mov::app {

using DisplayResult = std::expected<Displayed, fetch::Thrown>;

/// `wanted`'s display in `context`, on the global pool, as `plan`
/// (series_plan's) says: the series it shares, worded, else derived first. Not
/// for AwaitSeries, which starts nothing. It is a pool head: never cancel it,
/// drop a result no longer wanted (docs/gui-design.md §3.4). The pool may be
/// done before the caller attaches its then(), which then runs inside that
/// call.
[[nodiscard]] QFuture<DisplayResult> display_on_pool(Derivation wanted,
                                                     SeriesPlan plan,
                                                     DisplayContext context);

/// Drops `old`, usually the last owner of a display, on the pool: freeing a
/// year of minutes takes up to 4.5 ms (docs/chart-design.md §5.1). Call it once
/// nothing on this thread still shares what `old` holds.
template <class T>
void drop_on_pool(T old) {
  QThreadPool::globalInstance()->start(
      [old = std::move(old)]() mutable { const T gone = std::move(old); });
}

}  // namespace mov::app
