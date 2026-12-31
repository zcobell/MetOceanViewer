// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <optional>

#include "mov/core/time.hpp"
#include "mov/view/series_display.hpp"

namespace mov::view {

/// A station's peak against another's, each as peak_of tells it: the numbers
/// that the compared stations' rows have.
struct PeakAgainst {
  /// How much higher it is, below 0 for lower, in the unit of the two. nullopt
  /// where the heights do not compare: two units, or not one known datum.
  std::optional<double> higher;
  /// How much later it is, below 0 for earlier.
  std::chrono::milliseconds later;
  /// How well `later` is known: the coarser step of the two. 0 for two series
  /// without a step.
  std::chrono::milliseconds step;
  friend constexpr bool operator==(const PeakAgainst&,
                                   const PeakAgainst&) = default;
};

/// The peak of `series` against that of `other`, both in `within` (nullopt:
/// all they have). nullopt when either has none, for two different quantities
/// (a predicted water level is a water level), and for a difference of two
/// series, whose largest value is no peak. O(log n).
[[nodiscard]] std::optional<PeakAgainst> peak_against(
    const ShownSeries& series, const ShownSeries& other,
    const std::optional<core::TimeRange>& within);

}  // namespace mov::view
