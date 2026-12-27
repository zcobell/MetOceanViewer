// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/test/must.hpp"
#include "mov/view/column_grid.hpp"
#include "mov/view/decimate.hpp"
#include "mov/view/plot_series.hpp"
#include "mov/view/time_steps.hpp"

// What view::decimate and visible_range must give, written out plainly, for
// test_decimate.cpp and fuzz_decimate.cpp (so no Catch2 here), and the runs
// for test_plot_series.cpp. The runs come
// from K2's gap rule read off the original TimeSeries, the column summaries
// from core::index_window and core::summarize on it (docs/chart-design.md
// section 5.3), the polylines from a linear scan of every sample in view. Of
// the code under test only PlotSeries' packed times and values, and
// ColumnGrid's edge() and column_duration(), are used: not the runs, the gap
// tree, the min/max index or the grid's sample edges.

namespace mov::test::view {

/// The local step at steps[k]: the larger of the lower medians of the (up
/// to) 8 steps on either side; nullopt when there are none.
[[nodiscard]] inline std::optional<core::Time::duration> expected_local_step(
    std::span<const core::Time::duration> steps, std::size_t k) {
  const auto median = [steps](std::size_t lo, std::size_t hi) {
    std::vector<core::Time::duration> side;
    for (std::size_t i = lo; i < hi; ++i) {
      side.push_back(steps[i]);
    }
    std::ranges::sort(side);
    return side.empty() ? std::nullopt
                        : std::optional{side[(side.size() - 1) / 2]};
  };
  return std::max(median(k > 8 ? k - 8 : 0, k),
                  median(k + 1, std::min(steps.size(), k + 9)));
}

/// The lower median of the steps between the values, of 10 or more.
[[nodiscard]] inline std::optional<core::Time::duration>
expected_usual_interval(std::vector<core::Time::duration> steps) {
  if (steps.size() < 10) {
    return std::nullopt;
  }
  std::ranges::sort(steps);
  return steps[(steps.size() - 1) / 2];
}

/// Whether the line breaks across Missing samples at steps[k], the steps
/// being those between the values and `usual` their expected_usual_interval:
/// written as three separate questions, where PlotSeries finds one interval.
[[nodiscard]] inline bool expected_break_at_missing(
    std::span<const core::Time::duration> steps,
    std::optional<core::Time::duration> usual, std::size_t k) {
  using Duration = core::Time::duration;
  const auto alike = [](Duration of, Duration other) {
    return std::max(of, other) - std::min(of, other) <= of / 4;
  };
  const auto over = [](Duration step, Duration interval) {
    return step > interval and step - interval > interval / 4;
  };
  const Duration step = steps[k];
  // In a stretch of 12 steps of its own length: no break.
  std::size_t lo = k;
  while (lo > 0 and k - lo < 12 and alike(step, steps[lo - 1])) {
    --lo;
  }
  std::size_t hi = k + 1;
  while (hi < steps.size() and hi - k < 12 and alike(step, steps[hi])) {
    ++hi;
  }
  if (hi - lo >= 12) {
    return false;
  }
  // Longer than the usual interval, or none is known: a break.
  if (not usual or over(step, *usual)) {
    return true;
  }
  // Longer than each of 12 like steps right beside it: a break.
  const auto beside_faster = [&](std::vector<Duration> side) {
    return side.size() == 12 and std::ranges::all_of(side, [&](Duration other) {
             return alike(side.front(), other) and over(step, other);
           });
  };
  std::vector<Duration> before;
  for (std::size_t i = k; i > 0 and before.size() < 12; --i) {
    before.push_back(steps[i - 1]);
  }
  std::vector<Duration> after;
  for (std::size_t i = k + 1; i < steps.size() and after.size() < 12; ++i) {
    after.push_back(steps[i]);
  }
  return beside_faster(before) or beside_faster(after);
}

/// Where the runs end among the packed values, by K2's gap rule.
[[nodiscard]] inline std::vector<std::size_t> expected_run_ends(
    const core::TimeSeries& s) {
  const std::span<const core::Sample> samples = s.samples();
  std::vector<std::size_t> at;  // the values' indices in the series
  for (std::size_t i = 0; i < samples.size(); ++i) {
    if (samples[i].is_value()) {
      at.push_back(i);
    }
  }
  std::vector<core::Time::duration> row_steps;
  for (std::size_t i = 1; i < s.size(); ++i) {
    row_steps.push_back(
        mov::view::step_between(s.times()[i - 1], s.times()[i]));
  }
  std::vector<core::Time::duration> value_steps;
  for (std::size_t k = 1; k < at.size(); ++k) {
    value_steps.push_back(
        mov::view::step_between(s.times()[at[k - 1]], s.times()[at[k]]));
  }
  const std::optional<core::Time::duration> usual =
      expected_usual_interval(value_steps);
  const auto breaks_after = [&](std::size_t k) {
    const core::Time::duration step = value_steps[k];
    if (at[k + 1] == at[k] + 1) {
      // Over 3 local steps, with no product to overflow.
      const auto local = expected_local_step(row_steps, at[k]);
      return local.has_value() and
             (step - std::chrono::milliseconds{1}) / 3 >= *local;
    }
    if (std::ranges::any_of(samples.subspan(at[k], at[k + 1] - at[k]),
                            &core::Sample::is_dry)) {
      return true;
    }
    return expected_break_at_missing(value_steps, usual, k);
  };
  std::vector<std::size_t> ends;
  for (std::size_t k = 0; k + 1 < at.size(); ++k) {
    if (breaks_after(k)) {
      ends.push_back(k + 1);
    }
  }
  if (not at.empty()) {
    ends.push_back(at.size());
  }
  return ends;
}

/// A series, as decimate gets it and as the oracle reads it.
struct Subject {
  explicit Subject(core::TimeSeries s)
      : series{std::move(s)},
        plot{mov::view::PlotSeries::make(series)},
        run_ends{expected_run_ends(series)} {}

  core::TimeSeries series;
  mov::view::PlotSeries plot;
  std::vector<std::size_t> run_ends;
};

/// The packed samples in the grid's columns.
[[nodiscard]] inline core::Window samples_in(
    const mov::view::PlotSeries& p, const mov::view::ColumnGrid& grid) {
  const auto count_before = [&p](core::Time t) {
    return static_cast<std::size_t>(std::ranges::count_if(
        p.times(), [t](core::Time sample) { return sample < t; }));
  };
  return {.lo = count_before(grid.edge(0)),
          .hi = count_before(grid.edge(grid.size()))};
}

/// The gaps of at least a column between two samples in the grid, in time
/// order: with more than 255 the cap acts.
[[nodiscard]] inline std::vector<core::Time::duration> gaps_inside(
    const Subject& s, const mov::view::ColumnGrid& grid) {
  const core::Window in_view = samples_in(s.plot, grid);
  const std::span<const core::Time> times = s.plot.times();
  std::vector<core::Time::duration> out;
  for (const std::size_t i : s.run_ends) {
    if (in_view.lo < i and i < in_view.hi) {
      const auto width = mov::view::step_between(times[i - 1], times[i]);
      if (width >= grid.column_duration()) {
        out.push_back(width);
      }
    }
  }
  return out;
}

/// Whether the line breaks before each packed sample of [lo, hi], by the
/// rule of section 5.2; element 0 is sample lo. A break stands before sample
/// 0 and before the end of the samples, where there is nothing to join.
[[nodiscard]] inline std::vector<bool> expected_breaks(
    const Subject& s, core::Window in_view, const mov::view::ColumnGrid& grid) {
  const std::span<const core::Time> times = s.plot.times();
  // The cap: with more than 255 gaps inside, only those wider than the
  // 256th widest stay, there and across the ends.
  std::vector<core::Time::duration> inside = gaps_inside(s, grid);
  std::ranges::sort(inside, std::ranges::greater{});
  const auto drawn = [&](core::Time::duration width) {
    return width >= grid.column_duration() and
           (inside.size() <= 255 or width > inside[255]);
  };
  std::vector<bool> breaks;
  for (std::size_t i = in_view.lo; i <= in_view.hi; ++i) {
    breaks.push_back(i == 0 or i == times.size() or
                     (std::ranges::binary_search(s.run_ends, i) and
                      drawn(mov::view::step_between(times[i - 1], times[i]))));
  }
  return breaks;
}

[[nodiscard]] inline mov::view::Decimated expected_decimation(
    const Subject& subject, const mov::view::ColumnGrid& grid) {
  using mov::view::PlotPoint;
  const core::TimeSeries& s = subject.series;
  const mov::view::PlotSeries& p = subject.plot;
  const std::span<const core::Time> times = p.times();
  const core::Window in_view = samples_in(p, grid);
  const std::vector<bool> breaks = expected_breaks(subject, in_view, grid);
  const auto breaks_before = [&](std::size_t i) {
    return breaks[i - in_view.lo];
  };
  const auto sample = [&p, times](std::size_t i) {
    return PlotPoint{.t = times[i], .v = p.values()[i]};
  };

  mov::view::Decimated out;
  std::vector<PlotPoint> polyline;
  const auto inside = [&grid](const PlotPoint& point) {
    return grid.edge(0) <= point.t and point.t < grid.edge(grid.size());
  };
  const auto end_polyline = [&] {
    if (not polyline.empty() and std::ranges::all_of(polyline, inside) and
        mov::view::step_between(polyline.front().t, polyline.back().t) <
            grid.column_duration()) {
      out.markers.push_back(polyline.front());
    }
    if (polyline.size() > 1) {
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
    const core::ValueSummary bucket =
        mov::test::must(core::summarize(s.times().subspan(w.lo, w.hi - w.lo),
                                        s.samples().subspan(w.lo, w.hi - w.lo))
                            .summary());
    std::array<core::Extreme, 4> extremes{bucket.first(), bucket.min(),
                                          bucket.max(), bucket.last()};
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

/// The value range of the samples in `w`, one by one.
[[nodiscard]] inline std::optional<core::ValueRange> scanned_range(
    const core::TimeSeries& s, core::TimeRange w) {
  std::optional<core::ValueRange> out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    const core::Time t = s.times()[i];
    const std::optional<double> v = s.samples()[i].value();
    if (v and w.begin() <= t and t < w.end()) {
      out = out ? core::ValueRange{.min = std::min(out->min, *v),
                                   .max = std::max(out->max, *v)}
                : core::ValueRange{.min = *v, .max = *v};
    }
  }
  return out;
}

/// The first of decimate's stated bounds that `d` breaks, for the series `p`;
/// nullptr when it keeps them all.
[[nodiscard]] inline const char* broken_bound(
    const mov::view::Decimated& d, const mov::view::PlotSeries& p,
    const mov::view::ColumnGrid& grid) {
  const std::size_t most_points = (4 * grid.size()) + 2;
  const auto increasing = [](std::span<const mov::view::PlotPoint> points) {
    return std::ranges::adjacent_find(points, std::ranges::greater_equal{},
                                      &mov::view::PlotPoint::t) == points.end();
  };
  if (d.points.size() > most_points) {
    return "more than 4 columns + 2 points";
  }
  if (d.ends.size() > 256 or d.markers.size() > 256) {
    return "more than 256 lines or markers";
  }
  // Each reserved once, at these sizes: a vector that grew by doubling has
  // more, for nearly every size. The vectors that decimate keeps to itself
  // (the edges, the gaps and their widths) are not seen here.
  const core::Window in_view = samples_in(p, grid);
  const std::size_t most_polylines =
      std::max<std::size_t>(d.ends.size() + d.markers.size(), 1);
  if (d.points.capacity() >
          std::min(4 * grid.size(), in_view.hi - in_view.lo) + 2 or
      d.ends.capacity() > most_polylines or
      d.markers.capacity() > most_polylines) {
    return "a vector grew past its reservation";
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
