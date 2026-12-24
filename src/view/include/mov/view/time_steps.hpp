// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "mov/core/time.hpp"

/// The steps between a series' times, and their median: the one place the
/// chart (PlotSeries, docs/chart-design.md §5.1) and the Details footer
/// (DisplayedSeries::interval) take them. Total over every pair of times:
/// a TimeSeries admits times more than 2^63 ms apart, whose difference does
/// not fit a duration, so a step saturates at Time::duration's maximum
/// (292 million years) instead of overflowing.
namespace mov::view {

namespace detail {

/// |a - b| in milliseconds, exact for every pair: the difference of the two
/// counts in 64-bit unsigned arithmetic is exact modulo 2^64, and so exact.
[[nodiscard]] constexpr std::uint64_t distance(core::Time a,
                                               core::Time b) noexcept {
  const auto x = static_cast<std::uint64_t>(a.time_since_epoch().count());
  const auto y = static_cast<std::uint64_t>(b.time_since_epoch().count());
  return a < b ? y - x : x - y;
}

/// Where `t` lies in `window`, as a fraction of its width: below 0 before
/// it. The one formula for the time axis, so a tick and the cursor at one
/// time get one x.
[[nodiscard]] constexpr double fraction_in(core::TimeRange window,
                                           core::Time t) noexcept {
  const auto from_start = static_cast<double>(distance(window.begin(), t));
  return (t < window.begin() ? -from_start : from_start) /
         static_cast<double>(distance(window.begin(), window.end()));
}

}  // namespace detail

/// |later - earlier|, saturated at Time::duration's maximum.
[[nodiscard]] constexpr core::Time::duration step_between(
    core::Time earlier, core::Time later) noexcept {
  constexpr auto max =
      static_cast<std::uint64_t>(core::Time::duration::max().count());
  return core::Time::duration{static_cast<core::Time::duration::rep>(
      std::min(detail::distance(earlier, later), max))};
}

/// The steps between successive times: times.size() - 1 of them (none for
/// fewer than two times), each saturated (step_between).
[[nodiscard]] std::vector<core::Time::duration> steps_of(
    std::span<const core::Time> times);

/// The median of `steps`, the upper middle of an even count; nullopt when
/// there are none. Selects in place (std::nth_element), so it reorders
/// `steps`: a caller with other uses for them calls it last.
[[nodiscard]] std::optional<core::Time::duration> upper_median(
    std::span<core::Time::duration> steps) noexcept;

/// The median step between successive times (upper_median of steps_of);
/// nullopt for fewer than two times.
[[nodiscard]] std::optional<core::Time::duration> median_step(
    std::span<const core::Time> times);

}  // namespace mov::view
