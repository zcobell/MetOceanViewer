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

/// The mean time in which a line travels its whole range once, up or down.
using SwingTime = std::chrono::duration<double, std::milli>;

/// The swing time of `series`: the time that its line covers over its total
/// variation (the sum of its values' ups and downs) in units of its range. So
/// noise, and tides smaller than the largest, count as the part of a swing
/// they are, and the strokes of a mixed tide are closer together than a swing
/// time. The range is the whole series': one value ten times as far out makes
/// the others' swings a tenth.
///
/// Gaps do not count, unless every value stands alone. nullopt for a series
/// that never goes up or down. O(n): once a series, not once a frame.
[[nodiscard]] std::optional<SwingTime> swing_time(const PlotSeries& series);

/// The least width of a swing time at which dashes are still a line, in logical
/// pixels: Tokens.chartMinDashedSwing, five line widths, without high contrast
/// (tests/ui/test_tokens.cpp pins it). Chosen by eye. Where it is that wide, a
/// mixed tide's smaller strokes are about a dash's gap apart (4.5 px); once
/// they are closer than that the eye joins the dashes across them, into rows.
inline constexpr double min_dashed_swing_px = 7.5;

/// A plot's width and its min_dashed_swing_px, in one unit.
struct DashScale {
  double width_px;
  double min_swing_px;
};

/// Whether a line of `swing` is drawn with its dashes in a plot of a `window`'s
/// width: when its swing time is min_swing_px wide or wider. Else it is drawn
/// solid.
///
/// The answer depends on the scale of the time axis, and on nothing that the
/// window shows. So a pan that leaves the plot its width never changes the
/// answer, nor does the value axis; and zooming in changes it once.
[[nodiscard]] constexpr bool dashes_show(std::optional<SwingTime> swing,
                                         core::Time::duration window,
                                         DashScale scale) noexcept {
  return not swing or
         *swing * scale.width_px >= SwingTime{window} * scale.min_swing_px;
}

}  // namespace mov::view
