// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <variant>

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

/// One of the two has no values around the other's peak: its own may be higher
/// than what it has.
enum class PeakMissed : std::uint8_t {
  /// The other station, at this one's peak.
  by_other,
  /// This one, at the other's.
  by_this,
};
using PeakComparison = std::variant<PeakAgainst, PeakMissed>;

/// The peak of `series` against that of `other`, both in `within` (nullopt:
/// all they have). nullopt when either has none, for two different quantities
/// (a predicted water level is a water level), and for a difference of two
/// series, whose largest value is no peak. Values farther apart than an hour,
/// and than the series' own step, have a gap between them. O(log n), and O(n)
/// in a gap's samples.
[[nodiscard]] std::optional<PeakComparison> peak_against(
    const ShownSeries& series, const ShownSeries& other,
    const std::optional<core::TimeRange>& within);

}  // namespace mov::view
