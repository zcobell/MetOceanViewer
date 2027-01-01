// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/peak_against.hpp"

#include <algorithm>
#include <chrono>
#include <optional>
#include <span>
#include <variant>

#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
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

/// The longest step between two values of `series` that is no gap. One whose
/// own is longer, of daily values or of high and low waters, is allowed half as
/// much again: they do not come evenly.
[[nodiscard]] std::chrono::milliseconds longest_step(
    const ShownSeries& series) {
  const std::optional<core::Time::duration> own = series.plot().step();
  return own and *own > core::longest_filled_step ? *own + (*own / 2)
                                                  : core::longest_filled_step;
}

/// From the first time of either to the last one of either; nullopt when one
/// has none.
[[nodiscard]] std::optional<core::TimeRange> times_of_both(
    const ShownSeries& a, const ShownSeries& b) {
  const std::span<const core::Time> one = a.series().times();
  const std::span<const core::Time> two = b.series().times();
  if (one.empty() or two.empty()) {
    return std::nullopt;
  }
  // Half open: the last one is in it by a millisecond.
  const auto both = core::TimeRange::make(
      std::min(one.front(), two.front()),
      std::max(one.back(), two.back()) + core::Time::duration{1});
  return both ? std::optional{*both} : std::nullopt;
}

}  // namespace

std::optional<PeakComparison> peak_against(
    const ShownSeries& series, const ShownSeries& other,
    const std::optional<core::TimeRange>& within) {
  if (is_difference(series.role()) or is_difference(other.role())) {
    return std::nullopt;
  }
  const core::SeriesMeta& meta = series.series().meta();
  const core::SeriesMeta& other_meta = other.series().meta();
  const auto fault = why_not_compared(meta, other_meta);
  if (fault == core::ComparisonErrc::quantities_differ or
      fault == core::ComparisonErrc::direction) {
    return std::nullopt;
  }
  const bool values_compare = not fault and meta.unit() == other_meta.unit();
  const auto told = core::Overloaded{
      [values_compare](const core::PeakPair& peaks) -> PeakComparison {
        return PeakAgainst{
            .higher = values_compare
                          ? std::optional{peaks.one.value - peaks.other.value}
                          : std::nullopt,
            .later = core::delay_between(peaks.other, peaks.one),
            .step = peaks.step};
      },
      [](PeakMissed missed) -> PeakComparison { return missed; }};
  return (within ? within : times_of_both(series, other))
      .and_then([&](const core::TimeRange& compared) {
        return core::peaks_apart(
            {.series = series.series(), .longest_step = longest_step(series)},
            {.series = other.series(), .longest_step = longest_step(other)},
            compared);
      })
      .transform([&told](const core::PeaksApart& peaks) {
        return std::visit(told, peaks);
      });
}

}  // namespace mov::view
