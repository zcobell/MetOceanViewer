// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/gauge_comparison.hpp"

#include <QFuture>
#include <QLocale>
#include <QString>
#include <QThreadPool>
#include <QTimeZone>
#include <expected>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "mov/app/comparison_words.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/run_statistics.hpp"
#include "mov/app/skill_row.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/error.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/value_axis.hpp"

namespace mov::app {

namespace {

[[nodiscard]] std::optional<core::VerticalDatum> datum_of(
    const view::ShownSeries* series) {
  return series != nullptr ? series->series().meta().datum() : std::nullopt;
}

[[nodiscard]] StationNumbers numbers_of(const view::Compared& compared,
                                        view::LabelNotation notation,
                                        const GaugeComparison& work) {
  const QLocale locale;
  const comparison_words::PeakOf peak{
      .run = work.run, .peak = compared.peak, .unit = compared.skill.unit};
  return {.measures = skill_measures(
              compared, comparison_words::peak_remark(compared).toStdString()),
          .texts = comparison_words::measures(locale, compared, notation),
          .note = comparison_words::note(
              locale, std::span{&peak, 1}, notation,
              core::peak_is_lowest(compared.matched.quantity()), work.times)};
}

[[nodiscard]] StationComparison comparison_of(
    const std::shared_ptr<const view::DisplayedSeries>& gauge,
    const Derivation& station, const GaugeComparison& work) {
  const auto run = derive_series(station);
  const Statistics made =
      statistics_of({.shown = run,
                     .compared =
                         StatisticsSubject::AtGauge{
                             .gauge = gauge,
                             .quantity = work.quantity,
                             .runs = {{.run = run, .against = work.against}}},
                     .within = work.within,
                     .is_window = false});
  const view::ShownSeries* const observed =
      view::observed_series(*gauge, work.against);
  const view::ShownSeries* const modeled =
      view::modeled_series(*run, work.quantity);
  return {.numbers =
              made.each.front().transform([&](const view::Compared& compared) {
                return numbers_of(compared, observed->notation(), work);
              }),
          .run_datum = datum_of(modeled),
          .gauge_datum = datum_of(observed),
          .run_changes = changes_of(modeled),
          .gauge_changes = changes_of(observed)};
}

}  // namespace

std::vector<StationComparison> compare_at_gauge(const GaugeComparison& work) {
  const auto gauge = derive_series(work.gauge);
  return core::to_vector(work.stations |
                         std::views::transform([&](const Derivation& station) {
                           return comparison_of(gauge, station, work);
                         }));
}

QFuture<GaugeComparisonResult> compare_on_pool(GaugeComparison work) {
  return providers::run_guarded(
      *QThreadPool::globalInstance(),
      [work = std::move(work)]() -> GaugeComparisonResult {
        return compare_at_gauge(work);
      },
      [](fetch::Thrown thrown) noexcept -> GaugeComparisonResult {
        return std::unexpected{thrown};
      });
}

}  // namespace mov::app
