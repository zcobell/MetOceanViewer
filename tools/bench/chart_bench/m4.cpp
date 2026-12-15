// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "m4.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <span>
#include <vector>

namespace mov::bench {

namespace {

void append(const Run& run, std::size_t i, std::vector<Point>& out) {
  out.push_back({.time_ms = run.time_ms[i], .value = run.value[i]});
}

// The first, minimum, maximum and last sample of run[begin, end), begin < end,
// in index order, each index once.
void append_column(const Run& run, std::size_t begin, std::size_t end,
                   std::vector<Point>& out) {
  const std::span values = std::span{run.value}.subspan(begin, end - begin);
  const auto [lowest, highest] = std::ranges::minmax_element(values);
  std::array indices{
      begin,
      begin + static_cast<std::size_t>(std::distance(values.begin(), lowest)),
      begin + static_cast<std::size_t>(std::distance(values.begin(), highest)),
      end - 1};
  std::ranges::sort(indices);
  const auto duplicates = std::ranges::unique(indices);
  for (const std::size_t i : std::span{indices.begin(), duplicates.begin()}) {
    append(run, i, out);
  }
}

// Appends the decimated run; false if the run does not overlap the window
// (then nothing is appended).
bool append_run(const Run& run, TimeWindow window, std::size_t columns,
                std::vector<Point>& out) {
  const std::span times{run.time_ms};
  // [first, last): the samples inside the window.
  const auto first = static_cast<std::size_t>(
      std::ranges::lower_bound(times, window.first_ms) - times.begin());
  const auto last = static_cast<std::size_t>(
      std::ranges::upper_bound(times, window.last_ms) - times.begin());
  if (first == times.size() or last == 0) {
    return false;
  }
  const std::size_t inside = last - first;
  // inside <= 4 * columns, written so that it cannot overflow.
  const bool few = inside / 4 + (inside % 4 == 0 ? 0 : 1) <= columns;
  out.reserve(out.size() + (few ? inside : 4 * columns) + 2);
  if (first > 0) {
    append(run, first - 1, out);
  }
  if (few) {
    for (std::size_t i = first; i < last; ++i) {
      append(run, i, out);
    }
  } else {
    const double width =
        (window.last_ms - window.first_ms) / static_cast<double>(columns);
    std::size_t begin = first;
    for (std::size_t k = 1; k <= columns; ++k) {
      const double edge = window.first_ms + static_cast<double>(k) * width;
      const std::span rest = times.subspan(begin, last - begin);
      const std::size_t end =
          k == columns
              ? last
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
  if (last < times.size()) {
    append(run, last, out);
  }
  return true;
}

}  // namespace

Decimated m4_decimate(const Series& series, TimeWindow window,
                      std::size_t columns) {
  Decimated result;
  if (columns == 0 or not(window.first_ms < window.last_ms)) {
    return result;
  }
  for (const Run& run : series.runs) {
    const std::size_t start = result.points.size();
    if (append_run(run, window, columns, result.points) and start > 0) {
      result.run_starts.push_back(start);
    }
  }
  return result;
}

}  // namespace mov::bench
