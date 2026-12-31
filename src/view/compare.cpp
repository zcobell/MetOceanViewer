// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/compare.hpp"

#include <algorithm>
#include <expected>
#include <initializer_list>
#include <memory>
#include <variant>

#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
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
    Measure measure, const std::shared_ptr<const DisplayedSeries>& display) {
  const auto series_or = [&display](const ShownSeries* found, SitsOut why)
      -> std::expected<std::shared_ptr<const ShownSeries>, SitsOut> {
    if (found == nullptr) {
      return std::unexpected{why};
    }
    return std::shared_ptr<const ShownSeries>{display, found};
  };
  switch (measure) {
    case Measure::observed: {
      const ShownSeries* const run = of_run(*display);
      return series_or(run != nullptr
                           ? run
                           : first_of({SeriesRole::observed, SeriesRole::other,
                                       SeriesRole::predicted},
                                      *display),
                       NoObservations{});
    }
    case Measure::predicted:
      return series_or(first_of(SeriesRole::predicted, *display),
                       NoPredictions{});
    case Measure::residual:
      break;
  }
  return series_or(first_of(SeriesRole::residual, *display),
                   no_residual(*display));
}

bool is_stand_in(Measure measure, const ShownSeries& series) {
  return measure == Measure::observed and
         series.role() == SeriesRole::predicted;
}

}  // namespace mov::view
