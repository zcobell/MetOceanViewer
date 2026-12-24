// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/view/column_grid.hpp"
#include "mov/view/min_max_index.hpp"
#include "mov/view/plot_series.hpp"

/// M4 decimation (docs/chart-design.md sections 5.2 and 5.3, K2): the few
/// points of a series that draw the same line as all of them at a given
/// number of pixel columns.
namespace mov::view {

/// A point of a line in data coordinates.
struct PlotPoint {
  core::Time t;
  double v;
  friend constexpr bool operator==(PlotPoint, PlotPoint) = default;
};

/// The most polylines a series draws in one frame, lines and markers
/// together (K2): each line costs the renderer an object (P1), each marker
/// an item (P6).
inline constexpr std::size_t max_polylines = 256;

/// What to draw of one series: its lines in CSR form, line k being
/// points[ends[k - 1]] to points[ends[k] - 1] with ends[-1] taken as 0, and
/// the polylines of a single sample, which no line can show. In time order;
/// a line has at least two points.
struct Decimated {
  std::vector<PlotPoint> points;
  std::vector<std::size_t> ends;
  std::vector<PlotPoint> markers;

  /// Line k. Precondition: k < ends.size().
  [[nodiscard]] std::span<const PlotPoint> line(std::size_t k) const& noexcept {
    const std::size_t lo = k == 0 ? 0 : ends[k - 1];
    return std::span{points}.subspan(lo, ends[k] - lo);
  }
  std::span<const PlotPoint> line(std::size_t k) const&& = delete;

  friend bool operator==(const Decimated&, const Decimated&) = default;
};

/// The lines and markers of `series` over the grid's columns.
///
/// Polylines. With q the column duration, two neighbouring value samples in
/// the grid lie on one polyline when they are in one run or the gap between
/// their runs is shorter than q. So a gap of a column or more is drawn, and
/// a shorter one is a stroke within a column or between two neighbouring
/// ones.
///
/// The cap. When that leaves more than max_polylines, only the gaps wider
/// than the max_polylines-th widest are drawn. Equal gaps are then all drawn
/// or all joined, wherever the window starts, so fewer than max_polylines
/// polylines may remain (one, when all gaps are equal). A gap joined by the
/// cap can be wider than a column: up to grid.size() / max_polylines
/// columns, since max_polylines gaps at least as wide lie in the grid. That
/// is 10 columns of 2,560.
///
/// Points. A reduction by key over the packed samples, the key being
/// (polyline, column): each group gives its first sample, its first
/// smallest, its first largest and its last, each once, in time order. A
/// polyline that goes on past the grid also gets the sample just outside,
/// however far that is, so its line reaches the edge; when no sample lies in
/// the grid but a line crosses it, that is one line of two points. A gap
/// across an end of the grid is held to the same width as those inside, but
/// the cap does not count it.
///
/// The grid's end columns may reach up to a column beyond the window it was
/// made from, and so may the points: the caller clips to its plot area.
///
/// Total. At most 4 grid.size() + 2 points and max_polylines polylines
/// (ends.size() + markers.size()) for every input. For N samples, r runs and
/// p polylines before the cap, p being at most grid.size() (3 for a window
/// of more than 2^63 ms): O(grid.size() (block_size + log N) + p log r)
/// after sample_edges. It allocates at most six vectors, each once and at a
/// size bounded by the grid's: the sample edges, the gaps when more than one
/// run is in view, their widths when the cap acts, and the three it returns.
[[nodiscard]] Decimated decimate(const PlotSeries& series,
                                 const ColumnGrid& grid);

/// The smallest and largest value with a time in `window`; nullopt when
/// there is none. The samples just outside, which decimate adds, do not
/// count: autoscale (section 5.6) follows the window, not the columns. One
/// index_window and one index query: O(log N).
///
/// Inline on purpose: defined in decimate.cpp it is a second call of
/// MinMaxIndex::query there, and GCC 14 then no longer inlines the one in
/// decimate's column loop.
[[nodiscard]] inline std::optional<core::ValueRange> visible_range(
    const PlotSeries& series, core::TimeRange window) {
  const std::optional<Extrema> e =
      series.index().query(core::index_window(series.times(), window));
  if (not e) {
    return std::nullopt;
  }
  return core::ValueRange{.min = series.values()[e->min],
                          .max = series.values()[e->max]};
}

}  // namespace mov::view
