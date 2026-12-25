// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <optional>

#include "mov/core/time.hpp"
#include "mov/view/plot_series.hpp"

/// Whether the dashes of a line can be seen (docs/chart-design.md §5.2). A
/// year of tides on a chart 1,280 px wide goes up and down more than once a
/// pixel: its dashes merge into a surface, and cost by the line's length,
/// hundreds of times the chart's width.
namespace mov::view {

/// The mean time a line takes to go from the bottom of its range to the top,
/// or back.
using SwingTime = std::chrono::duration<double, std::milli>;

/// The swing time of `series`: its time from first to last value over the
/// number of times its values' ups and downs add up to its whole range. So
/// noise, and tides smaller than the largest, count as the part of a swing
/// they are. nullopt for a series that never goes up or down. O(n): once a
/// series, not once a frame.
[[nodiscard]] std::optional<SwingTime> swing_time(const PlotSeries& series);

/// The closest strokes up and down whose dashes are still a line, in logical
/// pixels: five of Tokens.chartSecondaryLineWidth (tests/ui/test_tokens.cpp
/// pins it). Chosen by eye. A mixed tide's smaller swings are closer together
/// than this average, here by about a dash's gap (4.5 px), and once they are
/// closer than that the eye joins the dashes across the strokes, into rows.
/// High contrast has the same limit, though its gaps are longer (7.5 px).
inline constexpr double min_dashed_swing_px = 7.5;

/// A plot's width and its min_dashed_swing_px, in one unit.
struct DashScale {
  double width_px;
  double min_swing_px = min_dashed_swing_px;
};

/// Whether a line of `swing` is drawn with its dashes in a plot of a `window`'s
/// width: when its strokes up and down are min_swing_px or more apart, on
/// average. Closer ones are drawn solid.
///
/// It asks the scale of the time axis, and nothing of what the window shows. So
/// a pan at a fixed zoom never changes the answer, nor does the value axis; and
/// zooming in changes it once.
[[nodiscard]] constexpr bool dashes_show(std::optional<SwingTime> swing,
                                         core::Time::duration window,
                                         DashScale scale) noexcept {
  return not swing or
         *swing * scale.width_px >= SwingTime{window} * scale.min_swing_px;
}

}  // namespace mov::view
