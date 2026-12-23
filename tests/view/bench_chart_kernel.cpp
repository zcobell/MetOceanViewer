// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The chart kernel at D69's workload (docs/chart-design.md section 2.3):
// 5 and 6 series of 525,600 one-minute values over 2,560 columns. Hidden
// ([.][benchmark]); run in a Release build:
//
//   build/release/tests/view/mov_view_tests "[chart_kernel][benchmark]"
//
// "frame" is the kernel's share of a frame for every series: the
// ColumnGrid, its sample edges (one lower_bound for the first edge, then an
// exponential search from a guess for each next one) and one MinMaxIndex
// query per column, yielding each column's first, min, max and last index
// ("of which" times the edges alone). It is timed zoomed out (the year,
// ~205 values a column), the costly zoom, where the edges' searches and the
// nodes are spread over the whole series, and at ~32 values a column, where
// the scans at the ends are longest but the frame touches little memory.
// Beside it, for scale, the same columns by a linear scan (min_element and
// max_element over the doubles, the GH1 bench's kernel) and by
// core::summarize over the samples (the oracle; ~38 ns a sample). Every
// kernel's answer is checked against the scan before anything is timed,
// and every timed body returns a checksum of the indices it found. These
// are warm-cache numbers: each iteration repeats the same frame.

#include <algorithm>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "chart_kernel_support.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/view/column_grid.hpp"
#include "mov/view/min_max_index.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using mov::test::view::Packed;
using std::chrono::milliseconds;

constexpr std::size_t series_count = 6;
constexpr std::size_t year_minutes = 525'600;
constexpr std::int64_t minute_ms = 60'000;
constexpr std::size_t width = 2'560;

/// One series as the chart holds it: the samples (for summarize), the
/// packed values and their index.
struct Shown {
  core::TimeSeries series;
  Packed packed;
  view::MinMaxIndex index;
};

/// A year at one minute from 2024-01-01, values a smooth tide plus noise,
/// no gaps (D69's series).
Shown year_series(std::uint64_t seed) {
  constexpr std::int64_t start = 1'704'067'200'000;
  mov::test::view::SplitMix rng{seed};
  core::TimeAxis times;
  std::vector<core::Sample> values;
  times.reserve(year_minutes);
  values.reserve(year_minutes);
  for (std::size_t i = 0; i < year_minutes; ++i) {
    const auto minute = static_cast<std::int64_t>(i);
    times.emplace_back(milliseconds{start + (minute * minute_ms)});
    // A triangle wave of 12.4 h and +-0.05 of noise, in steps of 0.001.
    const std::int64_t phase = minute % 744;
    const auto tide = static_cast<double>(phase < 372 ? phase : 744 - phase);
    const double noise = static_cast<double>(rng.below(100)) - 50.0;
    values.push_back(core::finite_or_missing((tide + noise) / 1000.0));
  }
  core::TimeSeries series = *core::TimeSeries::make(
      std::move(times), std::move(values), core::SeriesMeta{});
  Packed packed = mov::test::view::packed(series);
  view::MinMaxIndex index = view::MinMaxIndex::make(packed.values);
  return Shown{.series = std::move(series),
               .packed = std::move(packed),
               .index = std::move(index)};
}

/// A column's four indices into the packed arrays.
struct Column4 {
  std::size_t first;
  std::size_t min;
  std::size_t max;
  std::size_t last;
  friend bool operator==(const Column4&, const Column4&) = default;
};

std::vector<Column4> by_index(const Shown& s, const view::ColumnGrid& grid) {
  const std::vector<std::size_t> edges = grid.sample_edges(s.packed.times);
  std::vector<Column4> out;
  out.reserve(grid.size());
  for (std::size_t j = 0; j < grid.size(); ++j) {
    if (const auto e = s.index.query({.lo = edges[j], .hi = edges[j + 1]})) {
      out.push_back({.first = edges[j],
                     .min = e->min,
                     .max = e->max,
                     .last = edges[j + 1] - 1});
    }
  }
  return out;
}

/// The indices of every column, folded into one number, so that no query's
/// result is dead.
std::size_t checksum(const std::vector<Column4>& columns) {
  std::size_t sum = 0;
  for (const Column4& c : columns) {
    sum += c.first + (c.min ^ c.max) + c.last;
  }
  return sum;
}

/// The checksum of every column of the first `count` series.
template <class Kernel>
std::size_t frame(std::span<const Shown> shown, std::size_t count,
                  Kernel kernel) {
  std::size_t sum = 0;
  for (const Shown& s : shown.first(count)) {
    sum += checksum(kernel(s));
  }
  return sum;
}

std::vector<Column4> by_scan(const Shown& s, const view::ColumnGrid& grid) {
  const std::vector<std::size_t> edges = grid.sample_edges(s.packed.times);
  const std::span<const double> v = s.packed.values;
  std::vector<Column4> out;
  out.reserve(grid.size());
  for (std::size_t j = 0; j < grid.size(); ++j) {
    if (edges[j] < edges[j + 1]) {
      const auto part = v.subspan(edges[j], edges[j + 1] - edges[j]);
      out.push_back(
          {.first = edges[j],
           .min = edges[j] + static_cast<std::size_t>(
                                 std::ranges::min_element(part) - part.begin()),
           .max = edges[j] + static_cast<std::size_t>(
                                 std::ranges::max_element(part) - part.begin()),
           .last = edges[j + 1] - 1});
    }
  }
  return out;
}

/// The value count of every column's Bucket (summarize over the samples).
std::size_t by_summarize(const Shown& s, const view::ColumnGrid& grid) {
  const std::span<const core::Time> times = s.series.times();
  const std::vector<std::size_t> edges = grid.sample_edges(times);
  std::size_t values = 0;
  for (std::size_t j = 0; j < grid.size(); ++j) {
    const std::size_t n = edges[j + 1] - edges[j];
    values += core::summarize(times.subspan(edges[j], n),
                              s.series.samples().subspan(edges[j], n))
                  .values();
  }
  return values;
}

}  // namespace

TEST_CASE("the chart kernel at D69's workload",
          "[.][benchmark][chart_kernel]") {
  std::vector<Shown> shown;
  shown.reserve(series_count);
  for (std::uint64_t k = 0; k < series_count; ++k) {
    shown.push_back(year_series(k + 1));
  }
  const core::Time first = shown[0].packed.times.front();
  const core::Time past = shown[0].packed.times.back() + milliseconds{1};
  const view::Columns columns = view::Columns::clamped(width);
  const view::ColumnGrid year =
      view::ColumnGrid::make(*core::TimeRange::make(first, past), columns);
  // 32 values a column: 2,560 x 32 minutes from mid-year.
  const core::Time mid =
      first +
      milliseconds{static_cast<std::int64_t>(year_minutes / 2) * minute_ms};
  const view::ColumnGrid zoomed = view::ColumnGrid::make(
      *core::TimeRange::make(
          mid, mid + milliseconds{static_cast<std::int64_t>(width) * 32 *
                                  minute_ms}),
      columns);

  for (const Shown& s : shown) {
    REQUIRE(by_index(s, year) == by_scan(s, year));
    REQUIRE(by_index(s, zoomed) == by_scan(s, zoomed));
    REQUIRE(by_summarize(s, year) == year_minutes);
  }

  BENCHMARK_ADVANCED("build: MinMaxIndex::make alone, 5 x 525,600 values")(
      Catch::Benchmark::Chronometer meter) {
    // The values copied and the results kept outside the timed region:
    // PlotSeries moves in the vector it packed.
    const auto runs = static_cast<std::size_t>(meter.runs());
    std::vector<std::vector<double>> inputs;
    inputs.reserve(runs * 5);
    for (std::size_t r = 0; r < runs; ++r) {
      for (std::size_t k = 0; k < 5; ++k) {
        inputs.push_back(shown[k].packed.values);
      }
    }
    std::vector<view::MinMaxIndex> built(runs * 5);
    meter.measure([&](int run) {
      std::size_t sizes = 0;
      for (std::size_t k = 0; k < 5; ++k) {
        const std::size_t at = (static_cast<std::size_t>(run) * 5) + k;
        built[at] = view::MinMaxIndex::make(std::move(inputs[at]));
        sizes += built[at].size();
      }
      return sizes;
    });
  };
  const auto zoomed_out = [&](const Shown& s) {
    return by_index(s, view::ColumnGrid::make(
                           *core::TimeRange::make(first, past), columns));
  };
  const auto at_32 = [&](const Shown& s) { return by_index(s, zoomed); };
  BENCHMARK("frame, zoomed out: grid + MinMaxIndex, 5 series") {
    return frame(shown, 5, zoomed_out);
  };
  BENCHMARK("frame, zoomed out: grid + MinMaxIndex, 6 series") {
    return frame(shown, 6, zoomed_out);
  };
  BENCHMARK("of which ColumnGrid::sample_edges, zoomed out, 5 series") {
    std::size_t sum = 0;
    for (const Shown& s : std::span{shown}.first(5)) {
      const std::vector<std::size_t> edges = year.sample_edges(s.packed.times);
      sum += edges.back() + edges[edges.size() / 2];
    }
    return sum;
  };
  BENCHMARK("frame, 32 a column: grid + MinMaxIndex, 5 series") {
    return frame(shown, 5, at_32);
  };
  BENCHMARK("frame, 32 a column: grid + MinMaxIndex, 6 series") {
    return frame(shown, 6, at_32);
  };
  BENCHMARK("frame, zoomed out: min_element/max_element scan, 5 series") {
    return frame(shown, 5, [&](const Shown& s) { return by_scan(s, year); });
  };
  BENCHMARK("frame, 32 a column: min_element/max_element scan, 5 series") {
    return frame(shown, 5, [&](const Shown& s) { return by_scan(s, zoomed); });
  };
  BENCHMARK("frame, zoomed out: core::summarize, 5 series") {
    std::size_t values = 0;
    for (const Shown& s : std::span{shown}.first(5)) {
      values += by_summarize(s, year);
    }
    return values;
  };
}
