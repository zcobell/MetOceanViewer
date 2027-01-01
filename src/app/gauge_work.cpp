// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/gauge_work.hpp"

#include <QFuture>
#include <QLocale>
#include <QThreadPool>
#include <expected>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/comparison_words.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/run_statistics.hpp"
#include "mov/app/skill_row.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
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
                                        view::LabelNotation notation) {
  return {.measures = skill_measures(
              compared, comparison_words::peak_remark(compared).toStdString()),
          .texts = comparison_words::measures(QLocale{}, compared, notation),
          .notation = notation};
}

/// Never null.
using Series = std::shared_ptr<const view::DisplayedSeries>;
[[nodiscard]] InBothSystems<Series> in_both(Derivation of) {
  const auto in = [&of](core::UnitSystem units) {
    of.inputs.units = units;
    return derive_series(of);
  };
  return {.metric = in(core::UnitSystem::metric),
          .english = in(core::UnitSystem::english)};
}

[[nodiscard]] StationComparison comparison_of(const Series& gauge,
                                              const Series& run,
                                              const GaugeWork& work) {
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
                return numbers_of(compared, observed->notation());
              }),
          .run_datum = datum_of(modeled),
          .gauge_datum = datum_of(observed),
          .run_changes = changes_of(modeled),
          .gauge_changes = changes_of(observed)};
}

}  // namespace

std::vector<ComparedStation> compare_at_gauge(const GaugeWork& work) {
  const InBothSystems<Series> gauge = in_both(work.gauge);
  return core::to_vector(
      work.stations | std::views::transform([&](const GaugeWork::Station& at) {
        const InBothSystems<Series> run = in_both(at.run);
        return ComparedStation{
            .place = at.place,
            .comparisons = {
                .metric = comparison_of(gauge.metric, run.metric, work),
                .english = comparison_of(gauge.english, run.english, work)}};
      }));
}

QFuture<GaugeWorkResult> compare_on_pool(GaugeWork work) {
  return providers::run_guarded(
      *QThreadPool::globalInstance(),
      [work = std::move(work)]() -> GaugeWorkResult {
        return compare_at_gauge(work);
      },
      [](fetch::Thrown thrown) noexcept -> GaugeWorkResult {
        return std::unexpected{thrown};
      });
}

}  // namespace mov::app
