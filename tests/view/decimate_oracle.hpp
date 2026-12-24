// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/view/column_grid.hpp"
#include "mov/view/decimate.hpp"
#include "mov/view/plot_series.hpp"
#include "mov/view/time_steps.hpp"

// What view::decimate must give, written out plainly, for test_decimate.cpp
// and fuzz_decimate.cpp (so no Catch2 here). The column summaries come from
// core::index_window and core::summarize on the original TimeSeries
// (docs/chart-design.md section 5.3), the polylines from a linear scan of
// every sample in view: neither the min/max index, the gap tree nor the
// grid's sample edges is used.

namespace mov::test::view {

/// Whether the line breaks before each packed sample of [lo, hi], by the
/// rule of section 5.2; element 0 is sample lo. A break stands before sample
/// 0 and before the end of the samples, where there is nothing to join.
[[nodiscard]] inline std::vector<bool> expected_breaks(
    const mov::view::PlotSeries& p, core::Window in_view,
    core::Time::duration q) {
  const std::span<const core::Time> times = p.times();
  std::vector<bool> breaks(in_view.hi - in_view.lo + 1, false);
  std::vector<core::Time::duration> inside;
  for (std::size_t i = in_view.lo; i <= in_view.hi; ++i) {
    if (i == 0 or i == times.size()) {
      breaks[i - in_view.lo] = true;
      continue;
    }
    const bool run_starts =
        std::ranges::binary_search(p.runs().ends(), i);  // a run ends at i
    const core::Time::duration width =
        mov::view::step_between(times[i - 1], times[i]);
    if (run_starts and width >= q) {
      breaks[i - in_view.lo] = true;
      if (in_view.lo < i and i < in_view.hi) {
        inside.push_back(width);
      }
    }
  }
  // The cap: with more than 255 inside the view, only gaps wider than the
  // 256th widest of them stay, there and across its ends.
  if (inside.size() > 255) {
    std::ranges::sort(inside, std::ranges::greater{});
    const core::Time::duration joined = inside[255];
    for (std::size_t i = std::max<std::size_t>(in_view.lo, 1);
         i <= in_view.hi and i < times.size(); ++i) {
      if (mov::view::step_between(times[i - 1], times[i]) <= joined) {
        breaks[i - in_view.lo] = false;
      }
    }
  }
  return breaks;
}

[[nodiscard]] inline mov::view::Decimated expected_decimation(
    const core::TimeSeries& s, const mov::view::PlotSeries& p,
    const mov::view::ColumnGrid& grid) {
  using mov::view::PlotPoint;
  const std::span<const core::Time> times = p.times();
  const auto count_before = [times](core::Time t) {
    return static_cast<std::size_t>(std::ranges::count_if(
        times, [t](core::Time sample) { return sample < t; }));
  };
  const core::Window in_view{.lo = count_before(grid.edge(0)),
                             .hi = count_before(grid.edge(grid.size()))};
  const std::vector<bool> breaks =
      expected_breaks(p, in_view, grid.column_duration());
  const auto breaks_before = [&](std::size_t i) {
    return breaks[i - in_view.lo];
  };
  const auto sample = [&p, times](std::size_t i) {
    return PlotPoint{.t = times[i], .v = p.values()[i]};
  };

  mov::view::Decimated out;
  std::vector<PlotPoint> polyline;
  const auto end_polyline = [&] {
    if (polyline.size() == 1) {
      out.markers.push_back(polyline.front());
    } else if (polyline.size() > 1) {
      out.points.insert(out.points.end(), polyline.begin(), polyline.end());
      out.ends.push_back(out.points.size());
    }
    polyline.clear();
  };

  if (not breaks_before(in_view.lo)) {
    polyline.push_back(sample(in_view.lo - 1));
  }
  std::size_t column = 0;
  for (std::size_t lo = in_view.lo; lo < in_view.hi;) {
    if (lo > in_view.lo and breaks_before(lo)) {
      end_polyline();
    }
    while (grid.edge(column + 1) <= times[lo]) {
      ++column;
    }
    // The samples of this polyline in this column.
    std::size_t hi = lo + 1;
    while (hi < in_view.hi and times[hi] < grid.edge(column + 1) and
           not breaks_before(hi)) {
      ++hi;
    }
    const core::Window w = core::index_window(
        s.times(),
        *core::TimeRange::make(times[lo],
                               times[hi - 1] + std::chrono::milliseconds{1}));
    const std::optional<core::ValueSummary> bucket =
        core::summarize(s.times().subspan(w.lo, w.hi - w.lo),
                        s.samples().subspan(w.lo, w.hi - w.lo))
            .summary();
    std::array<core::Extreme, 4> extremes{bucket->first(), bucket->min(),
                                          bucket->max(), bucket->last()};
    std::ranges::sort(extremes, {}, &core::Extreme::time);
    const auto repeated =
        std::ranges::unique(extremes, {}, &core::Extreme::time);
    for (const core::Extreme& e :
         std::ranges::subrange(extremes.begin(), repeated.begin())) {
      polyline.push_back({.t = e.time, .v = e.value});
    }
    lo = hi;
  }
  if (not breaks_before(in_view.hi)) {
    polyline.push_back(sample(in_view.hi));
  }
  end_polyline();
  return out;
}

/// The first of decimate's stated bounds that `d` breaks, whatever the
/// series; nullptr when it keeps them all.
[[nodiscard]] inline const char* broken_bound(
    const mov::view::Decimated& d, const mov::view::ColumnGrid& grid) {
  const std::size_t most_points = (4 * grid.size()) + 2;
  const auto increasing = [](std::span<const mov::view::PlotPoint> points) {
    return std::ranges::adjacent_find(points, std::ranges::greater_equal{},
                                      &mov::view::PlotPoint::t) == points.end();
  };
  if (d.points.size() > most_points) {
    return "more than 4 columns + 2 points";
  }
  if (d.ends.size() + d.markers.size() > 256) {
    return "more than 256 polylines";
  }
  // A vector that outgrew its reservation would have grown past the bound.
  if (d.points.capacity() > most_points or d.ends.capacity() > 256 or
      d.markers.capacity() > 256) {
    return "a vector grew past its bound";
  }
  if (d.points.size() != (d.ends.empty() ? 0 : d.ends.back())) {
    return "the ends do not cover the points";
  }
  std::size_t lo = 0;
  for (const std::size_t end : d.ends) {
    if (end < lo + 2) {
      return "a line of fewer than two points";
    }
    lo = end;
  }
  if (not increasing(d.points) or not increasing(d.markers)) {
    return "the points are not in time order";
  }
  return nullptr;
}

}  // namespace mov::test::view
