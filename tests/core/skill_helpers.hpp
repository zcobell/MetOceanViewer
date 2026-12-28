// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Builders shared by the tests of the measures and of the peaks.

#pragma once

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <utility>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "series_ops_helpers.hpp"
#include "test_helpers.hpp"

namespace mov::test {

[[nodiscard]] constexpr core::Time at_minute(std::int64_t m) {
  return core::Time{std::chrono::minutes{m}};
}

[[nodiscard]] inline core::TimeRange minutes_between(std::int64_t first,
                                                     std::int64_t end) {
  return core::TimeRange::make(at_minute(first), at_minute(end)).value();
}

/// Water levels in meters on NAVD88: what the gauge and the run share unless
/// a test says otherwise.
[[nodiscard]] inline core::SeriesMeta navd_meters() {
  return level_meta(core::LengthUnit::meter, core::VerticalDatum::navd88);
}

/// A pair that must be comparable, in unit `in`.
[[nodiscard]] inline core::ObsVsModel pair_in(core::TimeSeries observed,
                                              core::TimeSeries modeled,
                                              const core::Unit& in) {
  auto pair = core::ObsVsModel::make(
      {.observed = std::move(observed), .modeled = std::move(modeled)}, in);
  REQUIRE(pair.has_value());
  return *std::move(pair);
}

/// In the unit of the observations.
[[nodiscard]] inline core::ObsVsModel pair_of(core::TimeSeries observed,
                                              core::TimeSeries modeled) {
  const core::Unit in = must(observed.meta().unit());
  return pair_in(std::move(observed), std::move(modeled), in);
}

}  // namespace mov::test
