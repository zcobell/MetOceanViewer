// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/dash.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>

#include "mov/core/series_ops.hpp"
#include "mov/view/plot_series.hpp"

namespace mov::view {

namespace {

/// What a stretch of a line covers: its time, and its ups and downs in ranges
/// of the series.
struct Sweep {
  SwingTime time;
  double swings;
};

}  // namespace

std::optional<SwingTime> swing_time(const PlotSeries& series) {
  const core::Window whole{.lo = 0, .hi = series.size()};
  const auto extremes = series.index().query(whole);
  if (not extremes) {
    return std::nullopt;
  }
  const std::span<const double> values = series.values();
  // In parts of the range, which itself may be more than a double holds.
  const double half_range =
      (values[extremes->max] / 2.0) - (values[extremes->min] / 2.0);
  if (not(half_range > 0.0)) {
    return std::nullopt;
  }
  // Of a window that is not empty.
  const auto sweep_of = [&](core::Window w) -> Sweep {
    const auto line = values.subspan(w.lo, w.hi - w.lo);
    const auto times = series.times();
    return {.time = SwingTime{times[w.hi - 1].time_since_epoch()} -
                    SwingTime{times[w.lo].time_since_epoch()},
            .swings = std::transform_reduce(
                line.begin() + 1, line.end(), line.begin(), 0.0, std::plus{},
                [half_range](double to, double from) {
                  return std::abs((to / 2.0) - (from / 2.0)) / half_range;
                })};
  };
  Sweep drawn = std::ranges::fold_left(
      series.runs() | std::views::transform(sweep_of),
      Sweep{.time = SwingTime::zero(), .swings = 0.0},
      [](Sweep a, Sweep b) -> Sweep {
        return {.time = a.time + b.time, .swings = a.swings + b.swings};
      });
  if (drawn.time == SwingTime::zero()) {
    // Every value stands alone. Zoomed out, the line is drawn through the gaps
    // between them (view::decimate).
    drawn = sweep_of(whole);
  }
  if (not(drawn.swings > 0.0)) {
    return std::nullopt;
  }
  return drawn.time / drawn.swings;
}

}  // namespace mov::view
