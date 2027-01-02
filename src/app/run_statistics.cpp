// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/run_statistics.hpp"

#include <QFuture>
#include <QThreadPool>
#include <expected>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/core/to_vector.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/series_display.hpp"

namespace mov::app {

Statistics statistics_of(const StatisticsSubject& subject) {
  Statistics made{
      .each = {},
      .at_same_times = {},
      .notations = {},
      .tiles = view::tiles_of(subject.shown->series, subject.within),
      .gauge_tiles = {}};
  if (not subject.compared) {
    return made;
  }
  const StatisticsSubject::AtGauge& at = *subject.compared;
  made.each = core::to_vector(
      at.runs |
      std::views::transform(
          [&at, &subject](const ComparedSeries& s) -> view::Comparison {
            if (s.run == nullptr) {
              return std::unexpected{view::NotCompared{
                  view::NoSeries{.of = view::NoSeries::Of::run}}};
            }
            return view::compare_shown({.gauge = *at.gauge,
                                        .against = s.against,
                                        .run = *s.run,
                                        .quantity = at.quantity},
                                       subject.within);
          }));
  made.at_same_times = view::at_same_times(made.each);
  made.notations = core::to_vector(
      at.runs | std::views::transform([&at](const ComparedSeries& s) {
        const view::ShownSeries* const observed =
            view::observed_series(*at.gauge, s.against);
        return observed != nullptr
                   ? observed->notation()
                   : view::LabelNotation{view::FixedNotation{.decimals = 0}};
      }));
  made.gauge_tiles = view::tiles_of(at.gauge->series, subject.within);
  return made;
}

QFuture<StatisticsResult> statistics_on_pool(StatisticsSubject subject) {
  return providers::run_guarded(
      *QThreadPool::globalInstance(),
      [subject = std::move(subject)]() -> StatisticsResult {
        return statistics_of(subject);
      },
      [](fetch::Thrown thrown) noexcept -> StatisticsResult {
        return std::unexpected{thrown};
      });
}

}  // namespace mov::app
