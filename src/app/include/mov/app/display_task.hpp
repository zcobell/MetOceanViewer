// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFuture>
#include <QThreadPool>
#include <expected>
#include <memory>
#include <type_traits>
#include <utility>

#include "mov/app/displayed.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/view/series_display.hpp"

/// A display made and freed off the GUI thread: what Details does for the
/// selected station and CompareData for each member.
namespace mov::app {

using DisplayResult = std::expected<Displayed, fetch::Thrown>;

/// The display in `context` of the series `from` says, on the global pool:
/// derived first when they are not at hand. It is a pool head: never cancel
/// it, drop a result no longer wanted (docs/gui-design.md §3.4). The pool may
/// be done before the caller attaches its then(), which then runs inside that
/// call.
[[nodiscard]] QFuture<DisplayResult> display_on_pool(SeriesFrom from,
                                                     DisplayContext context);

/// Series alone, for a line in a chart whose texts are another station's.
using DerivedResult =
    std::expected<std::shared_ptr<const view::DisplayedSeries>, fetch::Thrown>;

/// derive_series on the global pool, a pool head as display_on_pool's.
[[nodiscard]] QFuture<DerivedResult> derive_on_pool(Derivation of);

/// Drops `old`, usually the last owner of a display, on the pool: freeing a
/// year of minutes takes up to 4.5 ms (docs/chart-design.md §5.1). Call it once
/// nothing on this thread still shares what `old` holds; it takes only what is
/// given up (an rvalue), since a copy would leave the caller the last owner.
template <class T>
  requires(std::is_object_v<T> and not std::is_const_v<T>)
void drop_on_pool(T&& old) {
  QThreadPool::globalInstance()->start([old = std::forward<T>(old)]() mutable {
    const T gone = std::move(old);
  });
}

}  // namespace mov::app
