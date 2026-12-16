// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "m4.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <span>
#include <vector>

namespace mov::bench {

namespace {

// The columns of a window: column k is [first + k·width, first + (k +
// 1)·width).
struct Grid {
  TimeWindow window;
  std::size_t columns;
  double width;

  // The column of a time inside the window (the last one is closed).
  [[nodiscard]] std::size_t column(double time_ms) const {
    const double k = std::floor((time_ms - window.first_ms) / width);
    return std::min(static_cast<std::size_t>(std::max(k, 0.0)), columns - 1);
  }
};

// The samples of `run` inside the window, [first, last), first < last, and
// the columns they fall in, [first_column, last_column].
struct Visible {
  const Run* run;
  std::size_t first;
  std::size_t last;
  std::size_t first_column;
  std::size_t last_column;

  [[nodiscard]] std::size_t inside() const { return last - first; }
  [[nodiscard]] std::size_t columns() const {
    return last_column - first_column + 1;
  }
  // At most 4 samples per column touched: all of them are kept. Written so
  // that it cannot overflow.
  [[nodiscard]] bool few() const {
    return inside() / 4 + (inside() % 4 == 0 ? 0 : 1) <= columns();
  }
  // The points this run adds, at most: its samples or 4 per column, and the
  // two neighbours.
  [[nodiscard]] std::size_t bound() const {
    return (few() ? inside() : 4 * columns()) + 2;
  }
};

// The part of `run` inside the window, if any of its span overlaps it.
[[nodiscard]] std::optional<Visible> visible(const Run& run, const Grid& grid) {
  const std::span times{run.time_ms};
  const auto first = static_cast<std::size_t>(
      std::ranges::lower_bound(times, grid.window.first_ms) - times.begin());
  const auto last = static_cast<std::size_t>(
      std::ranges::upper_bound(times, grid.window.last_ms) - times.begin());
  if (first == times.size() or last == 0) {
    return std::nullopt;  // the run ends before or starts after the window
  }
  if (first == last) {
    // The run spans the window without a sample inside: only the neighbours.
    return Visible{.run = &run,
                   .first = first,
                   .last = last,
                   .first_column = 0,
                   .last_column = 0};
  }
  return Visible{.run = &run,
                 .first = first,
                 .last = last,
                 .first_column = grid.column(times[first]),
                 .last_column = grid.column(times[last - 1])};
}

void append(const Run& run, std::size_t i, std::vector<Point>& out) {
  out.push_back({.time_ms = run.time_ms[i], .value = run.value[i]});
}

// The first, minimum, maximum and last sample of run[begin, end), begin < end,
// in index order, each index once. Of equal extremes the first is kept.
void append_column(const Run& run, std::size_t begin, std::size_t end,
                   std::vector<Point>& out) {
  const std::span values = std::span{run.value}.subspan(begin, end - begin);
  const auto offset = [&](auto it) {
    return begin + static_cast<std::size_t>(std::distance(values.begin(), it));
  };
  std::array indices{begin, offset(std::ranges::min_element(values)),
                     offset(std::ranges::max_element(values)), end - 1};
  std::ranges::sort(indices);
  const auto duplicates = std::ranges::unique(indices);
  for (const std::size_t i : std::span{indices.begin(), duplicates.begin()}) {
    append(run, i, out);
  }
}

void append_run(const Visible& v, const Grid& grid, std::vector<Point>& out) {
  const Run& run = *v.run;
  const std::span times{run.time_ms};
  if (v.first > 0) {
    append(run, v.first - 1, out);
  }
  if (v.few()) {
    for (std::size_t i = v.first; i < v.last; ++i) {
      append(run, i, out);
    }
  } else {
    std::size_t begin = v.first;
    for (std::size_t k = v.first_column; k <= v.last_column; ++k) {
      const double edge =
          grid.window.first_ms + static_cast<double>(k + 1) * grid.width;
      const std::span rest = times.subspan(begin, v.last - begin);
      const std::size_t end =
          k == v.last_column
              ? v.last
              : begin + static_cast<std::size_t>(
                            std::ranges::partition_point(
                                rest, [edge](double t) { return t < edge; }) -
                            rest.begin());
      if (end > begin) {
        append_column(run, begin, end, out);
      }
      begin = end;
    }
  }
  if (v.last < times.size()) {
    append(run, v.last, out);
  }
}

}  // namespace

Decimated m4_decimate(const Series& series, TimeWindow window,
                      std::size_t columns) {
  Decimated result;
  if (columns == 0 or not(window.first_ms < window.last_ms)) {
    return result;
  }
  const Grid grid{.window = window,
                  .columns = columns,
                  .width = (window.last_ms - window.first_ms) /
                           static_cast<double>(columns)};
  std::vector<Visible> runs;
  std::size_t bound = 0;
  for (const Run& run : series.runs) {
    if (const auto v = visible(run, grid)) {
      runs.push_back(*v);
      bound += v->bound();
    }
  }
  // Once: reserving per run would defeat the vector's geometric growth.
  result.points.reserve(bound);
  result.run_ends.reserve(runs.size());
  for (const Visible& v : runs) {
    append_run(v, grid, result.points);
    result.run_ends.push_back(result.points.size());
  }
  return result;
}

}  // namespace mov::bench
