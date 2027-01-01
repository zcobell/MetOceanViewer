// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <optional>
#include <variant>

#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/view/series_display.hpp"

namespace mov::view {

/// A station's peak against another's: the numbers that the compared stations'
/// rows have.
struct PeakAgainst {
  /// How much higher its value is, below 0 for lower, in the unit of the two.
  /// nullopt where the values do not compare: two units, or not one known
  /// datum.
  std::optional<double> higher;
  /// How much later it is, below 0 for earlier (core::delay_between).
  std::chrono::milliseconds later;
  /// How well `later` is known (core::PeakPair::step).
  std::chrono::milliseconds step;
  friend constexpr bool operator==(const PeakAgainst&,
                                   const PeakAgainst&) = default;
};

/// Who missed a peak: `one` is the station itself, `other` the other.
using core::PeakMissed;
using PeakComparison = std::variant<PeakAgainst, PeakMissed>;

/// The peak of `series` against that of `other`, both in `within` (nullopt:
/// all they have), as core::peaks_apart has them. nullopt when either has
/// none, for two different quantities (a predicted water level is a water
/// level), and for a difference of two series, whose largest value is no peak.
/// O(n).
[[nodiscard]] std::optional<PeakComparison> peak_against(
    const ShownSeries& series, const ShownSeries& other,
    const std::optional<core::TimeRange>& within);

}  // namespace mov::view
