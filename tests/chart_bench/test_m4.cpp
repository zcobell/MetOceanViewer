// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <functional>
#include <random>
#include <ranges>
#include <span>
#include <vector>

#include "m4.hpp"

namespace {

using mov::bench::Decimated;
using mov::bench::m4_decimate;
using mov::bench::Point;
using mov::bench::Run;
using mov::bench::Series;
using mov::bench::TimeWindow;

// A run at t = first, first + 1, ... with the given values.
Run make_run(double first, std::vector<double> values) {
  Run run{.time_ms = std::vector<double>(values.size()),
          .value = std::move(values)};
  for (std::size_t i = 0; i < run.time_ms.size(); ++i) {
    run.time_ms[i] = first + static_cast<double>(i);
  }
  return run;
}

std::vector<double> times_of(const Decimated& d) {
  std::vector<double> times;
  times.reserve(d.points.size());
  for (const Point& p : d.points) {
    times.push_back(p.time_ms);
  }
  return times;
}

std::vector<double> iota_values(std::size_t n) {
  std::vector<double> v(n);
  for (std::size_t i = 0; i < n; ++i) {
    v[i] = static_cast<double>(i);
  }
  return v;
}

}  // namespace

TEST_CASE("m4_decimate returns nothing for no columns or an empty window",
          "[chart_bench][m4]") {
  const Series series{.runs = {make_run(0.0, iota_values(10))}};
  CHECK(
      m4_decimate(series, {.first_ms = 0.0, .last_ms = 9.0}, 0).points.empty());
  CHECK(m4_decimate(series, {.first_ms = 5.0, .last_ms = 5.0}, 100)
            .points.empty());
  CHECK(m4_decimate(series, {.first_ms = 6.0, .last_ms = 5.0}, 100)
            .points.empty());
  CHECK(m4_decimate(series, {.first_ms = std::nan(""), .last_ms = 5.0}, 100)
            .points.empty());
  CHECK(m4_decimate(Series{}, {.first_ms = 0.0, .last_ms = 9.0}, 100)
            .points.empty());
}

TEST_CASE("m4_decimate keeps every sample when there are few",
          "[chart_bench][m4]") {
  // 10 samples inside, 4 x 3 columns = 12 allowed.
  const Series series{.runs = {make_run(0.0, iota_values(10))}};
  const Decimated d = m4_decimate(series, {.first_ms = 0.0, .last_ms = 9.0}, 3);
  CHECK(times_of(d) == std::vector<double>{0, 1, 2, 3, 4, 5, 6, 7, 8, 9});
  CHECK(d.run_ends == std::vector<std::size_t>{10});
}

TEST_CASE("m4_decimate keeps one sample beyond each edge of the window",
          "[chart_bench][m4]") {
  const Series series{.runs = {make_run(0.0, iota_values(10))}};
  // Inside: 3, 4, 5, 6; neighbours 2 and 7.
  CHECK(times_of(m4_decimate(series, {.first_ms = 2.5, .last_ms = 6.5}, 10)) ==
        std::vector<double>{2, 3, 4, 5, 6, 7});
  // Edges on samples: they are inside.
  CHECK(times_of(m4_decimate(series, {.first_ms = 3.0, .last_ms = 6.0}, 10)) ==
        std::vector<double>{2, 3, 4, 5, 6, 7});
}

TEST_CASE("m4_decimate keeps first, minimum, maximum and last of each column",
          "[chart_bench][m4]") {
  // 16 samples, 2 columns of 7.5 ms: [0, 7.5) holds 0..7, [7.5, 15] 8..15.
  std::vector<double> values(16, 0.0);
  values[2] = -3.0;  // minimum of column 0
  values[5] = 4.0;   // maximum of column 0
  values[9] = 7.0;   // maximum of column 1, before its minimum
  values[12] = -1.0;
  const Series series{.runs = {make_run(0.0, values)}};
  const Decimated d =
      m4_decimate(series, {.first_ms = 0.0, .last_ms = 15.0}, 2);
  CHECK(times_of(d) == std::vector<double>{0, 2, 5, 7, 8, 9, 12, 15});
  CHECK(d.points[1] == Point{.time_ms = 2.0, .value = -3.0});
  CHECK(d.points[5] == Point{.time_ms = 9.0, .value = 7.0});
}

TEST_CASE("m4_decimate keeps the first of equal extremes, as core::Bucket",
          "[chart_bench][m4]") {
  // One column of 5 samples (more than 4), maxima at 1 and 3: the first is
  // kept (std::minmax_element would keep the last).
  const Series series{.runs = {make_run(0.0, {1.0, 5.0, 0.0, 5.0, 2.0})}};
  const Decimated d = m4_decimate(series, {.first_ms = 0.0, .last_ms = 4.0}, 1);
  CHECK(times_of(d) == std::vector<double>{0, 1, 2, 4});
}

TEST_CASE("m4_decimate keeps each index once", "[chart_bench][m4]") {
  // Increasing values: each column's first is its minimum and its last its
  // maximum, so two points per column. 40 samples, 4 columns of 9.75 ms.
  const Series series{.runs = {make_run(0.0, iota_values(40))}};
  const Decimated d =
      m4_decimate(series, {.first_ms = 0.0, .last_ms = 39.0}, 4);
  CHECK(times_of(d) == std::vector<double>{0, 9, 10, 19, 20, 29, 30, 39});
}

TEST_CASE("m4_decimate bounds the output and keeps the extremes",
          "[chart_bench][m4]") {
  // A fixed seed: a failure must reproduce.
  std::seed_seq seed{7U};
  std::mt19937 engine{seed};
  std::vector<double> values(100'000);
  for (double& v : values) {
    v = static_cast<double>(engine() % 10'000U);
  }
  const Series series{.runs = {make_run(0.0, values)}};
  const TimeWindow window{.first_ms = 1'000.5, .last_ms = 90'000.5};
  constexpr std::size_t columns = 100;
  const Decimated d = m4_decimate(series, window, columns);

  CHECK(d.points.size() <= 4 * columns + 2);
  const std::vector<double> times = times_of(d);
  // Strictly increasing: no neighbour at or after the next.
  CHECK(std::ranges::adjacent_find(times, std::ranges::greater_equal{}) ==
        times.end());
  CHECK(d.points.front().time_ms == 1'000.0);  // left neighbour
  CHECK(d.points.back().time_ms == 90'001.0);  // right neighbour
  for (const Point& p : d.points) {
    CHECK(values[static_cast<std::size_t>(p.time_ms)] == p.value);
  }
  const auto inside = std::span{values}.subspan(1'001, 89'000);
  const auto [lowest, highest] = std::ranges::minmax(inside);
  CHECK(std::ranges::any_of(d.points,
                            [&](const Point& p) { return p.value == lowest; }));
  CHECK(std::ranges::any_of(
      d.points, [&](const Point& p) { return p.value == highest; }));
}

TEST_CASE("m4_decimate breaks the line between runs", "[chart_bench][m4]") {
  // Run A at 0..9, run B at 20..29.
  const Series series{.runs = {make_run(0.0, iota_values(10)),
                               make_run(20.0, iota_values(10))}};

  SECTION("a window over both runs") {
    const Decimated d =
        m4_decimate(series, {.first_ms = 5.0, .last_ms = 25.0}, 10);
    CHECK(times_of(d) ==
          std::vector<double>{4, 5, 6, 7, 8, 9, 20, 21, 22, 23, 24, 25, 26});
    CHECK(d.run_ends == std::vector<std::size_t>{6, 13});
  }
  SECTION("a window inside the gap is empty: nothing is drawn there") {
    const Decimated d =
        m4_decimate(series, {.first_ms = 12.0, .last_ms = 15.0}, 10);
    CHECK(d.points.empty());
    CHECK(d.run_ends.empty());
  }
  SECTION("a run that ends before the window adds no neighbour") {
    const Decimated d =
        m4_decimate(series, {.first_ms = 15.0, .last_ms = 21.0}, 10);
    CHECK(times_of(d) == std::vector<double>{20, 21, 22});
    CHECK(d.run_ends == std::vector<std::size_t>{3});
  }
  SECTION("a window before or after every run is empty") {
    CHECK(m4_decimate(series, {.first_ms = -5.0, .last_ms = -1.0}, 10)
              .points.empty());
    CHECK(m4_decimate(series, {.first_ms = 30.5, .last_ms = 40.0}, 10)
              .points.empty());
  }
  SECTION("a window of one run starts no other") {
    const Decimated d =
        m4_decimate(series, {.first_ms = 21.0, .last_ms = 22.0}, 10);
    CHECK(times_of(d) == std::vector<double>{20, 21, 22, 23});
    CHECK(d.run_ends == std::vector<std::size_t>{4});
  }
}

TEST_CASE("m4_decimate keeps a run that straddles the window",
          "[chart_bench][m4]") {
  // No sample inside [4, 6]: the line between 0 and 10 still crosses it.
  const Series series{
      .runs = {Run{.time_ms = {0.0, 10.0}, .value = {1.0, 2.0}}}};
  const Decimated d = m4_decimate(series, {.first_ms = 4.0, .last_ms = 6.0}, 5);
  CHECK(times_of(d) == std::vector<double>{0, 10});
  CHECK(d.run_ends == std::vector<std::size_t>{2});
}

TEST_CASE("m4_decimate decimates each run by the columns it touches",
          "[chart_bench][m4]") {
  // 100 runs of 100 samples, 10 ms apart, in 100 columns of 110 ms: a run
  // has 100 samples but touches one or two columns, so it keeps at most 8.
  constexpr std::size_t runs = 100;
  constexpr std::size_t columns = 100;
  Series series;
  for (std::size_t r = 0; r < runs; ++r) {
    series.runs.push_back(
        make_run(110.0 * static_cast<double>(r), iota_values(100)));
  }
  const Decimated d = m4_decimate(
      series, {.first_ms = 0.0, .last_ms = 110.0 * runs}, columns);
  REQUIRE(d.run_ends.size() == runs);
  std::size_t begin = 0;
  for (const std::size_t end : d.run_ends) {
    CHECK(end - begin <= 8);
    begin = end;
  }
  CHECK(d.points.size() <= 4 * (columns + runs) + 2 * runs);
}
