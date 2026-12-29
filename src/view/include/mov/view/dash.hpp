// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <chrono>
#include <optional>

#include "mov/core/time.hpp"
#include "mov/view/line_style.hpp"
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

/// A pattern's dash and the gap after it, in widths of the line.
struct Dash {
  double dash;
  double gap;
  [[nodiscard]] constexpr double period() const noexcept { return dash + gap; }
  friend constexpr bool operator==(const Dash&, const Dash&) = default;
};

/// The prediction's, which min_dashed_swing_widths was chosen for.
inline constexpr Dash short_dash{.dash = 4.0, .gap = 3.0};

/// The dash of a pattern; nullopt for a solid line. The screen's are
/// Tokens.lineDashes (tests/ui/test_tokens.cpp pins them to these).
[[nodiscard]] constexpr std::optional<Dash> dash_of(
    LinePattern pattern) noexcept {
  switch (pattern) {
    case LinePattern::short_dashes:
      return short_dash;
    case LinePattern::long_dashes:
      return Dash{.dash = 10.0, .gap = 3.0};
    case LinePattern::dotted:
      return Dash{.dash = 1.0, .gap = 2.0};
    case LinePattern::solid:
      break;
  }
  return std::nullopt;
}

/// The least width of a swing time at which short dashes are still a line, in
/// widths of the line. Chosen by eye, 7.5 px for the prediction's 1.5 px. Where
/// it is that wide, a mixed tide's smaller strokes are about a dash's gap apart
/// (4.5 px); once they are closer than that the eye joins the dashes across
/// them, into rows.
inline constexpr double min_dashed_swing_widths = 5.0;

/// How wide the lines are drawn: Tokens.chartLineWidth for an observed series
/// and for the water level of a run, whose role is `observed` too, and
/// Tokens.chartSecondaryLineWidth for the others. In logical pixels by default,
/// without high contrast (tests/ui/test_tokens.cpp pins them).
struct LineWidths {
  double observed = 2.0;
  double other = 1.5;
  friend constexpr bool operator==(const LineWidths&,
                                   const LineWidths&) = default;
};

/// The widths of a plot and of the line in it, in one unit.
struct DashScale {
  double width_px;
  double line_px;
};

/// Whether a line of `swing` is drawn with short dashes in a plot of a
/// `window`'s width: when its swing time is min_dashed_swing_widths wide or
/// wider. Else it is a band of color, and drawn solid whatever its pattern
/// (drawn_pattern).
///
/// The answer depends on the scale of the time axis, and on nothing that the
/// window shows. So a pan that leaves the plot its width never changes the
/// answer, nor does the value axis; and zooming in changes it once.
[[nodiscard]] constexpr bool dashes_show(std::optional<SwingTime> swing,
                                         core::Time::duration window,
                                         DashScale scale) noexcept {
  return not swing or
         *swing * scale.width_px >=
             SwingTime{window} * (min_dashed_swing_widths * scale.line_px);
}

/// What a line of `pattern` is stroked with in that plot: its pattern while
/// that can be seen, else a solid line. It is dashes_show's rule, with a least
/// swing that grows with the pattern's period: long dashes need strokes as much
/// farther apart as they are longer than the short ones. Dots need no less than
/// short dashes do: a line that is a band shows none, and would cost by its
/// length.
[[nodiscard]] constexpr LinePattern drawn_pattern(
    LinePattern pattern, std::optional<SwingTime> swing,
    core::Time::duration window, DashScale scale) noexcept {
  constexpr double short_period = short_dash.period();
  const std::optional<Dash> dash = dash_of(pattern);
  const double times =
      dash ? std::max(1.0, dash->period() / short_period) : 1.0;
  return dashes_show(
             swing, window,
             {.width_px = scale.width_px, .line_px = times * scale.line_px})
             ? pattern
             : LinePattern::solid;
}

}  // namespace mov::view
