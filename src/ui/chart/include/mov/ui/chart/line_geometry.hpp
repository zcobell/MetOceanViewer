// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QPointF>

/// Where a chart's points lie on its plot, for a line renderer
/// (docs/chart-design.md §3.2). Pure functions over doubles.
///
/// A place is a fraction of the plot: x from 0 at the window's start to 1 at
/// its end, y from 0 at the value axis' minimum to 1 at its maximum. These are
/// the fractions the view-model puts its ticks and its crosshair at, so a
/// renderer that draws (x, y) at (x * width, (1 - y) * height) agrees with
/// them, at any size.
namespace mov::ui {

/// The window (milliseconds since the epoch, as app::ChartWindow has them)
/// and the value axis of one plot. Each has min < max.
struct PlotAxes {
  double start_ms;
  double end_ms;
  double min_value;
  double max_value;
  friend bool operator==(const PlotAxes&, const PlotAxes&) = default;
};

/// How far past the plot's edges visible_part still draws, in plot widths and
/// heights: enough to hide a line's cut end behind the plot's clip (4 px of
/// the lowest plot, the overview's 64 px).
inline constexpr double overhang = 1.0 / 16.0;

/// The place of a sample (x in milliseconds, y a finite value).
[[nodiscard]] QPointF place(const PlotAxes& axes, QPointF sample) noexcept;

/// The places of the part of `line` that can be seen. `line`'s x does not
/// decrease, and its samples inside the window lie on the value axis.
///
/// The samples inside the window all stay. Of those outside only the nearest
/// at each end does, pulled along its segment to at most `overhang` past the
/// plot, or left out with its segment when that misses the plot. A renderer
/// has 32-bit vertices, and view::decimate gives a line the sample just
/// outside the window, which in a sparse series lies thousands of plot widths
/// away: 1e7 px off, where a float steps by a whole pixel. A dashed line would
/// also have its dashes laid along every pixel of it.
///
/// Fewer than two places (a line that ends exactly where the window starts)
/// make no line.
[[nodiscard]] QList<QPointF> visible_part(const PlotAxes& axes,
                                          const QList<QPointF>& line);

}  // namespace mov::ui
