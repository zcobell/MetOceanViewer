// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/comparison.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/time_span.hpp"

namespace mov::view {

namespace {

/// The first of `shown` that `is` holds for; null without one.
template <class Is>
[[nodiscard]] const ShownSeries* first_that(const DisplayedSeries& shown,
                                            Is is) {
  const auto found = std::ranges::find_if(shown.series, is);
  return found == shown.series.end() ? nullptr : &*found;
}

/// The measures of what is matched, with the peak found before.
[[nodiscard]] Comparison measured(core::Matched matched,
                                  core::PeakResult peak) {
  auto skill = core::skill(matched);
  if (not skill) {
    return std::unexpected{NotCompared{skill.error()}};
  }
  return Compared{.matched = std::move(matched),
                  .skill = *std::move(skill),
                  .peak = std::move(peak)};
}

/// Why nothing is compared in `asked`, where the run has no sample.
[[nodiscard]] NotCompared nothing_in(const core::TimeSeries& modeled) {
  const std::span<const core::Time> times = modeled.times();
  return times.empty()
             ? NotCompared{NoSeries{.of = NoSeries::Of::run}}
             : NotCompared{RunAtOtherTime{
                   .covers = {.first = times.front(), .last = times.back()}}};
}

}  // namespace

const ShownSeries* observed_series(const DisplayedSeries& gauge,
                                   const ComparedWith& against) {
  return std::visit(
      core::Overloaded{
          [&gauge](PredictedTide) {
            return first_that(gauge, [](const ShownSeries& series) {
              return series.role() == SeriesRole::predicted;
            });
          },
          [&gauge](const core::QuantityId& quantity) {
            return first_that(gauge, [&quantity](const ShownSeries& series) {
              return is_measured(series.role()) and
                     series.role() != SeriesRole::residual and
                     series.series().meta().quantity() == quantity;
            });
          }},
      against);
}

const ShownSeries* modeled_series(const DisplayedSeries& run,
                                  const core::QuantityId& quantity) {
  return first_that(run, [&quantity](const ShownSeries& series) {
    return series.series().meta().quantity() == quantity;
  });
}

std::expected<core::ObsVsModel, NotCompared> paired(
    const core::TimeSeries& observed, const core::TimeSeries& modeled) {
  const auto refused = [](core::ComparisonErrc why) {
    return NotCompared{why};
  };
  return core::comparable(observed.meta(), modeled.meta())
      .and_then([&] {
        // Which has a unit: else the two were refused.
        // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
        const core::Unit unit = *observed.meta().unit();
        return core::ObsVsModel::make(
            {.observed = observed, .modeled = modeled}, unit);
      })
      .transform_error(refused);
}

Comparison compare(const core::TimeSeries& observed,
                   const core::TimeSeries& modeled,
                   const core::TimeRange& asked) {
  const auto pair = paired(observed, modeled);
  if (not pair) {
    return std::unexpected{pair.error()};
  }
  if (not core::time_compared(*pair, asked)) {
    return std::unexpected{nothing_in(modeled)};
  }
  auto matched = core::matched(*pair, asked);
  if (not matched) {
    return std::unexpected{std::visit(
        [](const auto& why) { return NotCompared{why}; }, matched.error())};
  }
  return measured(*std::move(matched), core::peaks(*pair, asked));
}

Comparison compare_shown(const ShownPair& pair, const core::TimeRange& asked) {
  const ShownSeries* const observed = observed_series(pair.gauge, pair.against);
  const ShownSeries* const modeled = modeled_series(pair.run, pair.quantity);
  if (observed == nullptr or modeled == nullptr) {
    return std::unexpected{NotCompared{NoSeries{
        .of = observed == nullptr ? NoSeries::Of::gauge : NoSeries::Of::run}}};
  }
  return compare(observed->series(), modeled->series(), asked);
}

std::vector<Comparison> at_same_times(std::span<const Comparison> runs) {
  const std::vector<core::Time> common =
      core::common_times(core::filter_map(runs, [](const Comparison& run) {
        return run ? std::optional{run->matched} : std::nullopt;
      }));
  return core::to_vector(
      runs | std::views::transform([&common](const Comparison& run) {
        return run.and_then([&common](const Compared& of) -> Comparison {
          auto same = core::at_times(of.matched, common);
          if (not same) {
            return std::unexpected{NotCompared{same.error()}};
          }
          return measured(*std::move(same), of.peak);
        });
      }));
}

TimeSpan time_compared(const Compared& compared) noexcept {
  const std::span<const core::MatchedValue> values = compared.matched.values();
  return {.first = values.front().time, .last = values.back().time};
}

}  // namespace mov::view
