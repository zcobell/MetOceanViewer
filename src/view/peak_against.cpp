// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/peak_against.hpp"

#include <algorithm>
#include <chrono>
#include <optional>
#include <span>

#include "mov/core/meta.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/view/series_display.hpp"

namespace mov::view {

namespace {

/// Why the values of `a` and `b` do not compare; nullopt where they do. A
/// predicted level is compared with an observed one in the observed one's
/// place, whichever of the two it is here.
[[nodiscard]] std::optional<core::ComparisonErrc> why_not_compared(
    const core::SeriesMeta& a, const core::SeriesMeta& b) {
  const auto one = core::comparable(a, b);
  const auto other = core::comparable(b, a);
  if (one or other) {
    return std::nullopt;
  }
  return one.error() == core::ComparisonErrc::quantities_differ ? other.error()
                                                                : one.error();
}

[[nodiscard]] std::chrono::milliseconds step_of(const ShownSeries& series) {
  return series.plot().step().value_or(core::Time::duration::zero());
}

/// From the first time of either to the last one of either, which are two that
/// have a peak.
[[nodiscard]] std::optional<core::TimeRange> times_of_both(
    const ShownSeries& a, const ShownSeries& b) {
  const std::span<const core::Time> one = a.series().times();
  const std::span<const core::Time> two = b.series().times();
  // Half open: the last one is in it by a millisecond.
  const auto both = core::TimeRange::make(
      std::min(one.front(), two.front()),
      std::max(one.back(), two.back()) + core::Time::duration{1});
  return both ? std::optional{*both} : std::nullopt;
}

/// Whether `series` may have missed a peak at `t`.
[[nodiscard]] bool misses(const ShownSeries& series,
                          const core::TimeRange& within, core::Time t) {
  return core::lies_in_gap(
      series.series(), within, t,
      std::max(core::longest_filled_step, step_of(series)));
}

}  // namespace

std::optional<PeakComparison> peak_against(
    const ShownSeries& series, const ShownSeries& other,
    const std::optional<core::TimeRange>& within) {
  const std::optional<core::Extreme> peak = peak_of(series, within);
  const std::optional<core::Extreme> against = peak_of(other, within);
  if (not peak or not against or is_difference(series.role()) or
      is_difference(other.role())) {
    return std::nullopt;
  }
  const core::SeriesMeta& meta = series.series().meta();
  const core::SeriesMeta& other_meta = other.series().meta();
  const auto fault = why_not_compared(meta, other_meta);
  if (fault == core::ComparisonErrc::quantities_differ) {
    return std::nullopt;
  }
  if (const auto compared = within ? within : times_of_both(series, other)) {
    if (misses(other, *compared, peak->time)) {
      return PeakMissed::by_other;
    }
    if (misses(series, *compared, against->time)) {
      return PeakMissed::by_this;
    }
  }
  return PeakComparison{
      PeakAgainst{.higher = not fault and meta.unit() == other_meta.unit()
                                ? std::optional{peak->value - against->value}
                                : std::nullopt,
                  .later = peak->time - against->time,
                  .step = std::max(step_of(series), step_of(other))}};
}

}  // namespace mov::view
