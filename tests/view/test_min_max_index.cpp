// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// MinMaxIndex (mov/view/min_max_index.hpp) against a brute-force scan, and
// the column summaries it gives over ColumnGrid's own edges against
// core::summarize, the oracle of docs/chart-design.md section 5.3.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "chart_kernel_support.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/column_grid.hpp"
#include "mov/view/min_max_index.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using mov::test::view::SeriesShape;
using mov::test::view::SplitMix;

/// The first smallest and first largest of values[lo, hi) by
/// std::ranges::min_element and max_element, which return the first: the
/// definition the index must meet, by another algorithm than the index's
/// one-pass scan.
std::optional<view::Extrema> brute_force(std::span<const double> values,
                                         std::size_t lo, std::size_t hi) {
  hi = std::min(hi, values.size());
  if (lo >= hi) {
    return std::nullopt;
  }
  const auto part = values.subspan(lo, hi - lo);
  const auto offset = [&part](auto it) {
    return static_cast<std::size_t>(it - part.begin());
  };
  return view::Extrema{.min = lo + offset(std::ranges::min_element(part)),
                       .max = lo + offset(std::ranges::max_element(part))};
}

std::vector<double> seeded_values(std::uint64_t seed, std::size_t n,
                                  std::uint64_t levels) {
  SplitMix rng{seed};
  const std::uint64_t middle = levels / 2;  // values around 0
  std::vector<double> v(n);
  std::ranges::generate(v, [&rng, levels, middle] {
    return static_cast<double>(rng.below(levels)) - static_cast<double>(middle);
  });
  return v;
}

void check_every_window(const std::vector<double>& values) {
  const view::MinMaxIndex index = view::MinMaxIndex::make(values);
  REQUIRE(index.size() == values.size());
  for (std::size_t lo = 0; lo <= values.size() + 1; ++lo) {
    for (std::size_t hi = 0; hi <= values.size() + 2; ++hi) {
      INFO("n " << values.size() << ", [" << lo << ", " << hi << ")");
      REQUIRE(index.query(core::Window{.lo = lo, .hi = hi}) ==
              brute_force(values, lo, hi));
    }
  }
}

}  // namespace

TEST_CASE("MinMaxIndex answers every window at the block sizes",
          "[view][min_max_index]") {
  // Around one and two blocks (16, the linear scan below 32) and a few
  // levels of the pyramid, each with many ties (3 values) and few (1000).
  for (const std::size_t n :
       {0U,  1U,  2U,  15U, 16U, 17U, 31U, 32U,  33U,  47U,
        48U, 63U, 64U, 65U, 95U, 96U, 97U, 128U, 129U, 200U}) {
    for (const std::uint64_t levels : {1U, 3U, 1000U}) {
      check_every_window(seeded_values(n * 7919U + levels, n, levels));
    }
  }
}

TEST_CASE("MinMaxIndex keeps the first of equal extremes",
          "[view][min_max_index]") {
  // All equal: the first index is both extremes, in every window.
  check_every_window(std::vector<double>(100, 2.5));
  // Increasing and decreasing: the ends are the extremes.
  // (std::ranges::iota is below the library floor.)
  const std::vector<double> up = core::to_vector(
      std::views::iota(0, 100) |
      std::views::transform([](int i) { return static_cast<double>(i); }));
  check_every_window(up);
  const std::vector<double> down(up.rbegin(), up.rend());
  check_every_window(down);

  // The maximum twice, in two blocks far apart, the second in a node the
  // query reaches first from the right: the earlier one wins.
  std::vector<double> twice(4096, 0.0);
  twice[100] = 9.0;
  twice[4000] = 9.0;
  twice[50] = -9.0;
  twice[3000] = -9.0;
  const view::MinMaxIndex index = view::MinMaxIndex::make(twice);
  CHECK(index.query({.lo = 0, .hi = 4096}) ==
        view::Extrema{.min = 50, .max = 100});
  CHECK(index.query({.lo = 51, .hi = 4096}) ==
        view::Extrema{.min = 3000, .max = 100});
  CHECK(index.query({.lo = 101, .hi = 4096}) ==
        view::Extrema{.min = 3000, .max = 4000});
  // -0.0 before 0.0 is the first of equal values, both ways round.
  std::vector<double> zeros(64, 1.0);
  zeros[20] = -0.0;
  zeros[40] = 0.0;
  CHECK(view::MinMaxIndex::make(zeros).query({.lo = 0, .hi = 64}) ==
        view::Extrema{.min = 20, .max = 0});
  zeros[20] = 0.0;
  zeros[40] = -0.0;
  CHECK(view::MinMaxIndex::make(zeros).query({.lo = 0, .hi = 64}) ==
        view::Extrema{.min = 20, .max = 0});
}

TEST_CASE("MinMaxIndex answers random windows of a long series",
          "[view][min_max_index]") {
  // A year of one-minute values, few levels so that ties are everywhere;
  // windows of every width, up to the whole.
  constexpr std::size_t n = 525'600;
  const std::vector<double> values = seeded_values(42, n, 50);
  const view::MinMaxIndex index = view::MinMaxIndex::make(values);
  SplitMix rng{43};
  for (int k = 0; k < 2'000; ++k) {
    const std::size_t width = std::size_t{1} << rng.below(20);
    const std::size_t lo = rng.below(n);
    const std::size_t hi = lo + 1 + rng.below(width);
    INFO("[" << lo << ", " << hi << ")");
    REQUIRE(index.query({.lo = lo, .hi = hi}) == brute_force(values, lo, hi));
  }
  CHECK(index.query({.lo = 0, .hi = n}) == brute_force(values, 0, n));
}

TEST_CASE("MinMaxIndex is a value", "[view][min_max_index]") {
  const std::vector<double> values = seeded_values(5, 1000, 10);
  const view::MinMaxIndex a = view::MinMaxIndex::make(values);
  view::MinMaxIndex b = a;
  CHECK(b == a);
  CHECK(std::vector<double>(b.values().begin(), b.values().end()) == values);
  const view::MinMaxIndex moved = std::move(b);
  CHECK(moved == a);
  CHECK(moved.query({.lo = 3, .hi = 999}) == a.query({.lo = 3, .hi = 999}));
  CHECK(view::MinMaxIndex::make(seeded_values(6, 1000, 10)) != a);
  CHECK(view::MinMaxIndex{}.empty());
  CHECK(view::MinMaxIndex{}.query({.lo = 0, .hi = 1}) == std::nullopt);
}

TEST_CASE("each column's first, min, max and last are core::summarize's",
          "[view][min_max_index][column_grid]") {
  // The oracle (docs/chart-design.md section 5.3): over ColumnGrid's own
  // edges, core::summarize of the original series' samples in the column
  // gives a Bucket; the packed values' end samples and the index's extremes
  // must be its first, last, min and max, ties to the first occurrence.
  // Missing and Dry samples are left out of the packed arrays, as
  // PlotSeries leaves them out, and Bucket ignores them.
  const std::array shapes{
      SeriesShape{.size = 20'000,
                  .levels = 4,
                  .missing_per_mille = 100,
                  .dry_per_mille = 20,
                  .max_step = 3,
                  .start_ms = -5'000},
      SeriesShape{.size = 50'000,
                  .levels = 1'000,
                  .missing_per_mille = 0,
                  .dry_per_mille = 0,
                  .max_step = 60'000,
                  .start_ms = 1'700'000'000'000},
      SeriesShape{.size = 5'000,
                  .levels = 2,
                  .missing_per_mille = 500,
                  .dry_per_mille = 0,
                  .max_step = 10,
                  .start_ms = -1'000'000},
  };
  std::uint64_t seed = 100;
  for (const SeriesShape& shape : shapes) {
    const core::TimeSeries series =
        mov::test::view::seeded_series(seed++, shape);
    const mov::test::view::Packed packed = mov::test::view::packed(series);
    const view::MinMaxIndex index = view::MinMaxIndex::make(packed.values);
    const std::span<const core::Time> times = series.times();
    SplitMix rng{seed++};
    for (int k = 0; k < 40; ++k) {
      // A window inside the series or reaching past either end, over 1 to
      // 4,000 columns: from many samples a column to columns without any.
      const std::int64_t first = times.front().time_since_epoch().count();
      const std::int64_t last = times.back().time_since_epoch().count();
      const std::int64_t margin = (last - first) / 10;
      const std::int64_t a = rng.between(first - margin, last + margin);
      const std::int64_t b = rng.between(first - margin, last + margin);
      if (a == b) {
        continue;
      }
      const auto window = *core::TimeRange::make(
          core::Time{std::chrono::milliseconds{std::min(a, b)}},
          core::Time{std::chrono::milliseconds{std::max(a, b)}});
      const view::Columns n = view::Columns::clamped(1 + rng.below(4'000));
      const view::ColumnGrid grid = view::ColumnGrid::make(window, n);
      const std::vector<std::size_t> edges = grid.sample_edges(packed.times);
      REQUIRE(edges.size() == grid.size() + 1);
      for (std::size_t j = 0; j < grid.size(); ++j) {
        const core::TimeRange column = grid.column(j);
        const core::Window all = core::index_window(times, column);
        const core::Bucket oracle =
            core::summarize(times.subspan(all.lo, all.hi - all.lo),
                            series.samples().subspan(all.lo, all.hi - all.lo));
        const core::Window w{.lo = edges[j], .hi = edges[j + 1]};
        INFO("column " << j << " of " << grid.size());
        REQUIRE(w == core::index_window(packed.times, column));
        const std::optional<view::Extrema> ours = index.query(w);
        const std::optional<core::ValueSummary> s = oracle.summary();
        REQUIRE(ours.has_value() == s.has_value());
        if (not ours or not s) {
          continue;
        }
        const auto extreme = [&packed](std::size_t i) {
          return core::Extreme{.value = packed.values[i],
                               .time = packed.times[i]};
        };
        REQUIRE(extreme(w.lo) == s->first());
        REQUIRE(extreme(ours->min) == s->min());
        REQUIRE(extreme(ours->max) == s->max());
        REQUIRE(extreme(w.hi - 1) == s->last());
      }
    }
  }
}
