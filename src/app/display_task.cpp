// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/display_task.hpp"

#include <QFuture>
#include <QThreadPool>
#include <expected>
#include <utility>
#include <variant>

#include "mov/app/displayed.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/providers/guarded.hpp"

namespace mov::app {

QFuture<DisplayResult> display_on_pool(SeriesFrom from,
                                       DisplayContext context) {
  return providers::run_guarded(
      *QThreadPool::globalInstance(),
      [from = std::move(from),
       context = std::move(context)]() -> DisplayResult {
        return std::visit(core::Overloaded{[&](const ShareSeries& at_hand) {
                                             return worded(at_hand.series,
                                                           context);
                                           },
                                           [&](const Derivation& of) {
                                             return derive_display(of, context);
                                           }},
                          from);
      },
      [](fetch::Thrown thrown) noexcept -> DisplayResult {
        return std::unexpected{thrown};
      });
}

QFuture<DerivedResult> derive_on_pool(Derivation of) {
  return providers::run_guarded(
      *QThreadPool::globalInstance(),
      [of = std::move(of)]() -> DerivedResult { return derive_series(of); },
      [](fetch::Thrown thrown) noexcept -> DerivedResult {
        return std::unexpected{thrown};
      });
}

}  // namespace mov::app
