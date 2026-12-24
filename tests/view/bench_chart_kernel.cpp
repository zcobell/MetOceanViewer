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
//
// A second case ("[decimate]") times view::decimate over 6 series and the
// adversaries of K2, beside the sample edges alone and the edges with the
// queries: what is left is decimate's own, the polylines and writing the
// points. It prints the median and the p95 of its own frames, not Catch2's
// statistics: every scenario of a zoom runs once a round, in a random
// order, so a busy host slows them all alike. Runs of the process differ by
// more than rounds of one do: take several, on an idle node.

#include <algorithm>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <numeric>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "chart_kernel_support.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/column_grid.hpp"
#include "mov/view/decimate.hpp"
#include "mov/view/min_max_index.hpp"
#include "mov/view/plot_series.hpp"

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

/// 2024-01-01.
constexpr std::int64_t year_start = 1'704'067'200'000;

/// The shapes of a year of minutes: D69's series, and the adversaries of
/// K2 and section 4.
enum class Year : std::uint8_t {
  regular,
  every_second_dry,  // every value alone in its run
  outages,           // Missing for 1 to 600 minutes, about every 300
  cadence_change,    // 10 days of 1-minute steps, then 10 of 6-minute ones
  jitter             // each time up to 20 s late
};

/// A year from year_start, values a smooth tide plus noise.
core::TimeSeries year_of(std::uint64_t seed, Year shape) {
  mov::test::view::SplitMix rng{seed};
  mov::test::view::SplitMix shape_rng{~seed};
  core::TimeAxis times;
  std::vector<core::Sample> values;
  times.reserve(year_minutes);
  values.reserve(year_minutes);
  std::uint64_t down = 0;  // minutes left of the current outage
  for (std::size_t i = 0; i < year_minutes; ++i) {
    const auto minute = static_cast<std::int64_t>(i);
    if (shape == Year::cadence_change and (minute / 14'400) % 2 == 1 and
        minute % 6 != 0) {
      continue;
    }
    const std::int64_t late =
        shape == Year::jitter ? shape_rng.between(0, 20'000) : 0;
    times.emplace_back(milliseconds{year_start + (minute * minute_ms) + late});
    // A triangle wave of 12.4 h and +-0.05 of noise, in steps of 0.001.
    const std::int64_t phase = minute % 744;
    const auto tide = static_cast<double>(phase < 372 ? phase : 744 - phase);
    const double noise = static_cast<double>(rng.below(100)) - 50.0;
    if (shape == Year::outages and down == 0 and shape_rng.below(300) == 0) {
      down = 1 + shape_rng.below(600);
    }
    if (down > 0) {
      --down;
      values.emplace_back(core::Missing{});
    } else if (shape == Year::every_second_dry and i % 2 == 1) {
      values.emplace_back(core::Dry{});
    } else {
      values.push_back(core::finite_or_missing((tide + noise) / 1000.0));
    }
  }
  return *core::TimeSeries::make(std::move(times), std::move(values),
                                 core::SeriesMeta{});
}

Shown year_series(std::uint64_t seed) {
  core::TimeSeries series = year_of(seed, Year::regular);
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

/// A folded number of everything decimate gives.
std::size_t checksum(const view::Decimated& d) {
  std::size_t sum = d.points.size() + d.markers.size();
  if (not d.points.empty()) {
    sum +=
        static_cast<std::size_t>(d.points.back().t.time_since_epoch().count());
  }
  return std::accumulate(d.ends.begin(), d.ends.end(), sum);
}

/// The kernel alone on a PlotSeries: the grid's sample edges and one query
/// a column, nothing written.
std::size_t kernel_alone(const view::PlotSeries& s,
                         const view::ColumnGrid& grid) {
  const std::vector<std::size_t> edges = grid.sample_edges(s.times());
  std::size_t sum = 0;
  for (std::size_t j = 0; j < grid.size(); ++j) {
    if (const auto e = s.index().query({.lo = edges[j], .hi = edges[j + 1]})) {
      sum += edges[j] + (e->min ^ e->max) + edges[j + 1];
    }
  }
  return sum;
}

/// The grid's sample edges alone.
std::size_t edges_alone(const view::PlotSeries& s,
                        const view::ColumnGrid& grid) {
  const std::vector<std::size_t> edges = grid.sample_edges(s.times());
  return edges.back() + edges[edges.size() / 2];
}

/// One thing to time: a frame of 6 series, given the frame's number.
struct Scenario {
  std::string name;
  std::function<std::size_t(std::int64_t)> frame;
  std::vector<double> times_ms{};
};

/// The cache state a frame is timed in.
enum class Cache : std::uint8_t { warm, cold };

/// Streamed before each cold frame: 224 MiB, four times the 55 MB last-level
/// cache of the host the design's numbers come from (a Xeon E5-2696 v4).
constexpr std::size_t evicting_words = std::size_t{28} << 20U;

/// Times every scenario once a round, in an order drawn anew each round (one
/// that follows another over the same series finds it warmer), and prints
/// each one's median and p95. Warm: the round's previous frame runs untimed
/// first, as the last frame has in the application, a pan's step earlier;
/// without that, the scenarios' series (10 MB each) evict each other's.
/// Cold: memory of several times the cache is streamed first.
void time_interleaved(const std::string& title, std::vector<Scenario> scenarios,
                      Cache cache) {
  const bool cold = cache == Cache::cold;
  const std::int64_t rounds = cold ? 31 : 101;
  std::vector<std::uint64_t> evict(cold ? evicting_words : 0, 1);
  std::uint64_t sink = 0;
  mov::test::view::SplitMix rng{505};
  std::vector<std::size_t> order =
      core::to_vector(std::views::iota(std::size_t{0}, scenarios.size()));
  for (std::int64_t round = 1; round <= rounds; ++round) {
    for (std::size_t k = order.size(); k > 1; --k) {  // Fisher-Yates
      std::swap(order[k - 1], order[rng.below(k)]);
    }
    for (const std::size_t at : order) {
      Scenario& s = scenarios[at];
      if (cold) {
        std::ranges::for_each(evict,
                              [&sink](std::uint64_t& x) { sink += ++x; });
      } else {
        sink += s.frame(round - 1);
      }
      const auto begin = std::chrono::steady_clock::now();
      sink += s.frame(round);
      const std::chrono::duration<double, std::milli> took =
          std::chrono::steady_clock::now() - begin;
      s.times_ms.push_back(took.count());
    }
  }
  std::cout << title << (cold ? ", cold cache" : "") << " (checksum " << sink
            << ")\n";
  for (Scenario& s : scenarios) {
    std::ranges::sort(s.times_ms);
    std::cout << "  " << s.name << ": median "
              << s.times_ms[s.times_ms.size() / 2] << " ms, p95 "
              << s.times_ms[s.times_ms.size() * 95 / 100] << " ms\n";
  }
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

TEST_CASE("view::decimate over 6 series at D69's workload",
          "[.][benchmark][chart_kernel][decimate]") {
  struct Shape {
    std::string name;
    std::vector<view::PlotSeries> plots;
  };
  std::vector<Shape> shapes;
  for (const auto& [name, year] :
       {std::pair{"no gaps", Year::regular},
        std::pair{"every second sample Dry", Year::every_second_dry},
        std::pair{"outages of 1 to 600 minutes", Year::outages},
        std::pair{"1- and 6-minute steps by turns", Year::cadence_change},
        std::pair{"times up to 20 s late", Year::jitter}}) {
    std::vector<view::PlotSeries> plots;
    plots.reserve(series_count);
    for (std::uint64_t k = 0; k < series_count; ++k) {
      plots.push_back(view::PlotSeries::make(year_of(k + 1, year)));
    }
    shapes.push_back({.name = name, .plots = std::move(plots)});
  }
  const view::Columns columns = view::Columns::clamped(width);

  // `count` minutes from the middle of the year (from its start when that
  // is the whole of it), panned by `pan` ms a frame; decimate over every
  // shape and, unless `decimate_only`, what it is made of beside it.
  const auto scenarios = [&](std::int64_t count, std::int64_t pan,
                             bool decimate_only) {
    const auto year = static_cast<std::int64_t>(year_minutes);
    const std::int64_t begin =
        year_start + (count == year ? 0 : (year / 2) * minute_ms);
    const auto grid_at = [begin, count, pan, columns](std::int64_t round) {
      const core::Time from{milliseconds{begin + (round * pan)}};
      return view::ColumnGrid::make(
          *core::TimeRange::make(from, from + milliseconds{count * minute_ms}),
          columns);
    };
    const auto each = [grid_at](const std::vector<view::PlotSeries>& shown,
                                auto kernel) {
      return [&shown, grid_at, kernel](std::int64_t round) {
        const view::ColumnGrid grid = grid_at(round);
        return std::accumulate(shown.begin(), shown.end(), std::size_t{0},
                               [&](std::size_t sum, const view::PlotSeries& s) {
                                 return sum + kernel(s, grid);
                               });
      };
    };
    // As the application: every series' last drawing lives until its next
    // one replaces it.
    const auto drawn = [grid_at](const std::vector<view::PlotSeries>& shown) {
      return
          [&shown, grid_at, held = std::vector<view::Decimated>(shown.size())](
              std::int64_t round) mutable {
            const view::ColumnGrid grid = grid_at(round);
            std::size_t sum = 0;
            for (std::size_t k = 0; k < shown.size(); ++k) {
              held[k] = view::decimate(shown[k], grid);
              sum += checksum(held[k]);
            }
            return sum;
          };
    };
    std::vector<Scenario> out;
    for (const Shape& shape : shapes) {
      if (not decimate_only) {
        out.push_back({.name = shape.name + ", sample edges alone",
                       .frame = each(shape.plots, edges_alone)});
        out.push_back({.name = shape.name + ", edges and queries alone",
                       .frame = each(shape.plots, kernel_alone)});
      }
      out.push_back(
          {.name = shape.name + ", decimate", .frame = drawn(shape.plots)});
    }
    return out;
  };

  constexpr auto year = static_cast<std::int64_t>(year_minutes);
  constexpr auto w = static_cast<std::int64_t>(width);
  time_interleaved("zoomed out", scenarios(year, 0, false), Cache::warm);
  time_interleaved("zoomed out", scenarios(year, 0, true), Cache::cold);
  // A third of a column (205 min) a frame.
  time_interleaved("zoomed out, pan sweep",
                   scenarios(year, 68 * minute_ms, true), Cache::warm);
  time_interleaved("32 samples a column", scenarios(32 * w, 0, true),
                   Cache::warm);
  time_interleaved("32 samples a column", scenarios(32 * w, 0, true),
                   Cache::cold);
  // The most gaps before the cap: a column of 2 minutes, and with every
  // second sample Dry one of 2 minutes in each, 2,560 a series.
  time_interleaved("2 samples a column", scenarios(2 * w, 0, true),
                   Cache::warm);
  time_interleaved("1 sample a column", scenarios(w, 0, true), Cache::warm);
}
