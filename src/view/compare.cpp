// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/compare.hpp"

#include <algorithm>
#include <expected>
#include <initializer_list>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <variant>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/series_display.hpp"

namespace mov::view {

namespace {

/// The first series of `role`; nullptr without one.
const ShownSeries* first_of(SeriesRole role, const DisplayedSeries& display) {
  const auto found =
      std::ranges::find(display.series, role, &ShownSeries::role);
  return found == display.series.end() ? nullptr : &*found;
}

/// The first series of the first of `roles` that has one.
const ShownSeries* first_of(std::initializer_list<SeriesRole> roles,
                            const DisplayedSeries& display) {
  for (const SeriesRole role : roles) {
    if (const ShownSeries* found = first_of(role, display)) {
      return found;
    }
  }
  return nullptr;
}

/// The series that a run's station is compared by: its water level, else its
/// first; nullptr without a run's series.
const ShownSeries* of_run(const DisplayedSeries& display) {
  const auto level =
      std::ranges::find_if(display.series, [](const ShownSeries& s) {
        return s.role() == SeriesRole::model and
               s.series().meta().quantity() ==
                   core::QuantityId{core::Quantity::water_level};
      });
  return level != display.series.end() ? &*level
                                       : first_of(SeriesRole::model, display);
}

/// Why `display`, which has no residual, has none. With a prediction it is
/// the observed half that is missing; without one it is the prediction (a wave
/// height, a gauge without tides).
SitsOut no_residual(const DisplayedSeries& display) {
  if (display.residual_error) {
    return ResidualUndefined{.why = *display.residual_error};
  }
  if (display.series.empty() or
      first_of(SeriesRole::predicted, display) != nullptr) {
    return NoObservations{};
  }
  return NoPredictions{};
}

}  // namespace

std::expected<std::shared_ptr<const ShownSeries>, SitsOut> member_series(
    SeriesMeasure measure,
    const std::shared_ptr<const DisplayedSeries>& display) {
  const auto series_or = [&display](const ShownSeries* found, SitsOut why)
      -> std::expected<std::shared_ptr<const ShownSeries>, SitsOut> {
    if (found == nullptr) {
      return std::unexpected{why};
    }
    return std::shared_ptr<const ShownSeries>{display, found};
  };
  switch (measure) {
    case SeriesMeasure::observed: {
      const ShownSeries* const run = of_run(*display);
      return series_or(run != nullptr
                           ? run
                           : first_of({SeriesRole::observed, SeriesRole::other,
                                       SeriesRole::predicted},
                                      *display),
                       NoObservations{});
    }
    case SeriesMeasure::predicted:
      return series_or(first_of(SeriesRole::predicted, *display),
                       NoPredictions{});
    case SeriesMeasure::residual:
      break;
  }
  return series_or(first_of(SeriesRole::residual, *display),
                   no_residual(*display));
}

bool is_stand_in(const Measure& measure, const ShownSeries& series) {
  return measure == Measure{SeriesMeasure::observed} and
         series.role() == SeriesRole::predicted;
}

// ---- The runs' measures
// ------------------------------------------------------

std::optional<LayerId> run_of(const Measure& /*measure*/) noexcept {
  return std::nullopt;
}

bool is_difference(const Measure& measure) noexcept {
  const auto* const own = std::get_if<SeriesMeasure>(&measure);
  return own != nullptr and is_difference(*own);
}

std::vector<Measure> measures(std::span<const LayerId> /*runs*/) {
  return core::to_vector(
      series_measures |
      std::views::transform([](SeriesMeasure own) { return Measure{own}; }));
}

std::optional<core::QuantityId> compared_quantity(
    const std::shared_ptr<const DisplayedSeries>& /*display*/) {
  return std::nullopt;
}

RunAnswer run_lines(const std::shared_ptr<const DisplayedSeries>& /*member*/,
                    const std::shared_ptr<const DisplayedSeries>& /*run*/,
                    const ComparedWith& /*against*/,
                    const core::QuantityId& /*quantity*/) {
  return std::unexpected{SitsOut{NoStationOfRun{}}};
}

RunAnswer own_run_lines(
    const std::shared_ptr<const DisplayedSeries>& /*member*/) {
  return std::unexpected{SitsOut{NoStationOfRun{}}};
}

std::expected<std::shared_ptr<const ShownSeries>, SitsOut> run_series(
    const Measure& /*measure*/, const RunLines& /*lines*/) {
  return std::unexpected{SitsOut{NoStationOfRun{}}};
}

}  // namespace mov::view
