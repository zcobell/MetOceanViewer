// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// M4 decimation for the chart benchmark (GH1, docs/gui-design.md §9). Qt-free.
//
// A stand-in owned by the benchmark: Phase 5 designs the real decimation
// (over core::TimeSeries and core::Bucket, series_ops.hpp) and its chart
// model. This one exists so the benchmark measures Qt Graphs fed with what
// Phase 5 will feed it: at most four points per pixel column. M4 is Jugel et
// al., "M4: A Visualization-Oriented Time Series Data Aggregation", PVLDB
// 7(10), 2014.

#include <cstddef>
#include <vector>

namespace mov::bench {

/// One sample: time in milliseconds since the Unix epoch (what Qt Graphs'
/// DateTimeAxis takes as x) and a finite value.
struct Point {
  double time_ms;
  double value;
  friend constexpr bool operator==(const Point&, const Point&) = default;
};

/// A gap-free stretch of a series: times strictly increasing, values finite,
/// both of the same length (preconditions; make_series keeps them).
struct Run {
  std::vector<double> time_ms;
  std::vector<double> value;
};

/// A series is its gap-free runs in time order; a gap lies between two runs.
/// There is no in-band gap marker.
struct Series {
  std::vector<Run> runs;
};

/// The visible time range, first_ms < last_ms (a precondition the
/// decimation checks: an empty or inverted range decimates to nothing).
struct TimeWindow {
  double first_ms;
  double last_ms;
  friend constexpr bool operator==(const TimeWindow&,
                                   const TimeWindow&) = default;
};

/// The decimated points of every run that reaches the window, run after run.
/// Run r's points end at run_ends[r] (one past its last point), so the chart
/// draws each run as its own line and breaks it at the gaps.
struct Decimated {
  std::vector<Point> points;
  std::vector<std::size_t> run_ends;
};

/// M4 decimation of `series` over `window` drawn `columns` pixels wide.
///
/// The window is cut into `columns` equal columns, [first + k·w,
/// first + (k + 1)·w) with the last one closed. For each run whose time span
/// (first to last sample) overlaps the window:
/// - the last sample before the window and the first after it are kept, so
///   the line runs to the plot's edges;
/// - if the run has at most 4 samples per column it touches, they are all
///   kept;
/// - otherwise each column keeps the run's first, minimum, maximum and last
///   sample in it, in time order, each once. Of equal minima (maxima) the
///   first is kept, as core::Bucket does.
///
/// At most 4 × (columns + runs) + 2 × runs points. Returns nothing when
/// `columns` is 0 or the window is empty.
[[nodiscard]] Decimated m4_decimate(const Series& series, TimeWindow window,
                                    std::size_t columns);

}  // namespace mov::bench
