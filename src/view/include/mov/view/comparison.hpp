// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "mov/core/pair_moments.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/time_span.hpp"

/// A run against the gauge beside it, as the comparison in Details tells it: a
/// row for each run, with its measures and its peak or why it has none. Pure
/// functions of series that are in the display units already; run them on the
/// pool.
namespace mov::view {

/// The series of `gauge` that a run is compared with: what was measured of the
/// quantity, or the tide. Null without one.
[[nodiscard]] const ShownSeries* observed_series(const DisplayedSeries& gauge,
                                                 const ComparedWith& against);
const ShownSeries* observed_series(DisplayedSeries&&,
                                   const ComparedWith&) = delete;
/// The series of `run` that is compared. Null without one.
[[nodiscard]] const ShownSeries* modeled_series(
    const DisplayedSeries& run, const core::QuantityId& quantity);
const ShownSeries* modeled_series(DisplayedSeries&&,
                                  const core::QuantityId&) = delete;

/// The run has nothing in the time asked for, but at another.
struct RunAtOtherTime {
  TimeSpan covers;
  friend constexpr bool operator==(const RunAtOtherTime&,
                                   const RunAtOtherTime&) = default;
};
/// The gauge has no series of what the run is compared with, or the run none of
/// the quantity, or one without a sample.
struct NoSeries {
  enum class Of : std::uint8_t { gauge, run };
  Of of;
  friend constexpr bool operator==(NoSeries, NoSeries) = default;
};
/// Why a run has no measures.
using NotCompared =
    std::variant<core::ComparisonErrc, NoSeries, RunAtOtherTime,
                 core::StepTooLong, core::TooFewTimes, core::NonFiniteMoments>;

struct Compared {
  /// What `skill` is of.
  core::Matched matched;
  core::Skill skill;
  core::PeakResult peak;
  friend bool operator==(const Compared&, const Compared&) = default;
};
using Comparison = std::expected<Compared, NotCompared>;

/// The two in the unit of `observed`, or why they are not compared.
[[nodiscard]] std::expected<core::ObsVsModel, NotCompared> paired(
    const core::TimeSeries& observed, const core::TimeSeries& modeled);

/// The two within `asked`, in the unit of the observations. O(n log m), and a
/// copy of each where the two can be compared.
[[nodiscard]] Comparison compare(const core::TimeSeries& observed,
                                 const core::TimeSeries& modeled,
                                 const core::TimeRange& asked);

/// A run's station and its gauge, as they are shown, and what of each is
/// compared.
struct ShownPair {
  const DisplayedSeries& gauge;
  const ComparedWith& against;
  const DisplayedSeries& run;
  const core::QuantityId& quantity;
};
/// compare of the two series of `pair`.
[[nodiscard]] Comparison compare_shown(const ShownPair& pair,
                                       const core::TimeRange& asked);

/// The comparisons of several runs with one gauge, each at the times that all
/// those of them have that can be compared. Runs with no two times in common
/// are TooFewTimes, and one that has no measures stays as it is. A peak is
/// still that of the whole time: it needs no common times.
[[nodiscard]] std::vector<Comparison> at_same_times(
    std::span<const Comparison> runs);

/// From the first time at which both have a value to the last.
[[nodiscard]] TimeSpan time_compared(const Compared& compared) noexcept;

}  // namespace mov::view
