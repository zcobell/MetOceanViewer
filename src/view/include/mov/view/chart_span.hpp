// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <chrono>
#include <concepts>
#include <optional>
#include <ranges>
#include <utility>

#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/view/plot_series.hpp"
#include "mov/view/series_display.hpp"

/// The time a chart spans (docs/chart-design.md section 5.4, K8).
namespace mov::view {

/// The smallest range that holds both; nullopt is the identity.
[[nodiscard]] constexpr std::optional<core::TimeRange> join_spans(
    const std::optional<core::TimeRange>& a,
    const std::optional<core::TimeRange>& b) noexcept {
  if (not a or not b) {
    return a ? a : b;
  }
  return *core::TimeRange::make(std::ranges::min(a->begin(), b->begin()),
                                std::ranges::max(a->end(), b->end()));
}

/// From `first` to a millisecond past `last`; nullopt for Time's last instant
/// alone, which no half-open range holds.
[[nodiscard]] constexpr std::optional<core::TimeRange> span_of(
    core::Time first, core::Time last) noexcept {
  const core::Time end =
      last < core::Time::max() ? last + std::chrono::milliseconds{1} : last;
  const auto span = core::TimeRange::make(first, end);
  return span ? std::optional{*span} : std::nullopt;
}

/// From the series' first time to a millisecond past its last, so the
/// half-open range holds every sample, Missing and Dry ones included.
/// nullopt for a series without samples, and for one whose only sample is at
/// Time's last instant, which no half-open range holds.
[[nodiscard]] inline std::optional<core::TimeRange> samples_span(
    const core::TimeSeries& series) noexcept {
  if (series.empty()) {
    return std::nullopt;
  }
  return span_of(series.times().front(), series.times().back());
}

/// The same from the first value to the last: a series' Missing rows are no
/// data to show. nullopt without a value.
[[nodiscard]] inline std::optional<core::TimeRange> values_span(
    const PlotSeries& series) noexcept {
  if (series.times().empty()) {
    return std::nullopt;
  }
  return span_of(series.times().front(), series.times().back());
}

/// The span of a chart of `shown`: the range that was requested, if one was,
/// joined with every series' samples_span. A station that stopped reporting
/// shows the empty stretch after its last sample. nullopt when nothing was
/// requested and no series has a sample.
template <std::ranges::input_range R>
  requires std::convertible_to<std::ranges::range_reference_t<R>,
                               const ShownSeries&>
[[nodiscard]] std::optional<core::TimeRange> chart_span(
    std::optional<core::TimeRange> requested, R&& shown) {
  return std::ranges::fold_left(
      std::forward<R>(shown), requested,
      [](const std::optional<core::TimeRange>& span, const ShownSeries& s) {
        return join_spans(span, samples_span(s.series()));
      });
}

}  // namespace mov::view
