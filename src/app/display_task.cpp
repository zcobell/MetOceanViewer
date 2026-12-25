// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/display_task.hpp"

#include <QFuture>
#include <QThreadPool>
#include <expected>
#include <utility>
#include <variant>

#include "mov/app/displayed.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/providers/guarded.hpp"

namespace mov::app {

QFuture<DisplayResult> display_on_pool(Derivation wanted, SeriesPlan plan,
                                       DisplayContext context) {
  return providers::run_guarded(
      *QThreadPool::globalInstance(),
      [wanted = std::move(wanted), plan = std::move(plan),
       context = std::move(context)]() -> DisplayResult {
        const auto* share = std::get_if<ShareSeries>(&plan);
        return share != nullptr ? worded(share->series, context)
                                : derive_display(wanted, context);
      },
      [](fetch::Thrown thrown) noexcept -> DisplayResult {
        return std::unexpected{thrown};
      });
}

}  // namespace mov::app
