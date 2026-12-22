// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// ColumnGrid's properties (mov/view/column_grid.hpp) over seeded windows of
// every scale, from a few milliseconds to the whole of Time: the edges
// cover the window, sit at absolute multiples of q, stay put under a pan,
// and the sample edges are core::index_window's. The fixed cases are in
// test_column_grid_constexpr.cpp.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <ranges>
#include <set>
#include <span>
#include <vector>

#include "chart_kernel_support.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/view/column_grid.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using mov::test::view::SplitMix;
using std::chrono::milliseconds;

constexpr std::int64_t int64_min = std::numeric_limits<std::int64_t>::min();
constexpr std::int64_t int64_max = std::numeric_limits<std::int64_t>::max();

std::int64_t ms_of(core::Time t) { return t.time_since_epoch().count(); }

core::Time at(std::int64_t ms) { return core::Time{milliseconds{ms}}; }

/// A seeded window: its start anywhere in [lo, hi - 1], its span 1 to
/// max_span ms (cut at hi).
core::TimeRange seeded_window(SplitMix& rng, std::int64_t lo, std::int64_t hi,
                              std::uint64_t max_span) {
  const std::int64_t begin = rng.between(lo, hi - 1);
  const std::uint64_t room =
      static_cast<std::uint64_t>(hi) - static_cast<std::uint64_t>(begin);
  const std::uint64_t span = 1 + rng.below(std::min(room, max_span));
  return *core::TimeRange::make(
      at(begin),
      at(static_cast<std::int64_t>(static_cast<std::uint64_t>(begin) + span)));
}

/// The span in ms, exact (unsigned).
std::uint64_t span_of(core::TimeRange w) {
  return static_cast<std::uint64_t>(ms_of(w.end())) -
         static_cast<std::uint64_t>(ms_of(w.begin()));
}

void check_grid(core::TimeRange window, view::Columns n) {
  const view::ColumnGrid g = view::ColumnGrid::make(window, n);
  INFO("window [" << ms_of(window.begin()) << ", " << ms_of(window.end())
                  << "), n " << n.count());
  // q = ceil(span / n), which for span >= 1 is (span - 1) / n + 1 (and so
  // at least 1); reported as a duration, saturated.
  const std::uint64_t q = ((span_of(window) - 1) / n.count()) + 1;
  const std::uint64_t reported =
      static_cast<std::uint64_t>(g.column_duration().count());
  REQUIRE(reported == std::min(q, static_cast<std::uint64_t>(int64_max)));

  REQUIRE(g.size() >= 1);
  REQUIRE(g.size() <= n.count() + 1);
  // The columns cover the window and no more columns than that.
  REQUIRE(g.edge(0) <= window.begin());
  REQUIRE(window.begin() < g.edge(1));
  REQUIRE(g.edge(g.size() - 1) < window.end());
  REQUIRE(window.end() <= g.edge(g.size()));
  // One check per grid, not per column: a grid has up to 65,537.
  const auto columns = std::views::iota(std::size_t{0}, g.size());
  CHECK(std::ranges::all_of(columns, [&g](std::size_t j) {
    return g.edge(j) < g.edge(j + 1) and g.column(j).begin() == g.edge(j) and
           g.column(j).end() == g.edge(j + 1);
  }));
  if (q > static_cast<std::uint64_t>(int64_max)) {
    return;
  }
  // Every edge that did not saturate is a multiple of q, so every column
  // that did not is q long.
  const auto qs = static_cast<std::int64_t>(q);
  const auto edges = std::views::iota(std::size_t{0}, g.size() + 1);
  CHECK(std::ranges::all_of(edges, [&g, qs](std::size_t j) {
    const std::int64_t e = ms_of(g.edge(j));
    const bool saturated =
        (j == 0 and e == int64_min) or (j == g.size() and e == int64_max);
    return saturated or e % qs == 0;
  }));
  CHECK(std::ranges::all_of(columns, [&g, qs](std::size_t j) {
    return j == 0 or j + 1 == g.size() or
           g.edge(j + 1) - g.edge(j) == milliseconds{qs};
  }));
}

/// The same span panned by `by` ms: every edge of the panned grid that lies
/// within the first grid's columns is one of the first grid's edges.
void check_pan(core::TimeRange window, view::Columns n, std::int64_t by) {
  const view::ColumnGrid g = view::ColumnGrid::make(window, n);
  const auto panned = *core::TimeRange::make(window.begin() + milliseconds{by},
                                             window.end() + milliseconds{by});
  const view::ColumnGrid h = view::ColumnGrid::make(panned, n);
  REQUIRE(h.column_duration() == g.column_duration());
  const auto g_edges =
      std::views::iota(std::size_t{0}, g.size() + 1) |
      std::views::transform([&g](std::size_t j) { return ms_of(g.edge(j)); });
  const std::set<std::int64_t> edges(g_edges.begin(), g_edges.end());
  INFO("pan " << by);
  CHECK(std::ranges::all_of(
      std::views::iota(std::size_t{0}, h.size() + 1), [&](std::size_t j) {
        const core::Time e = h.edge(j);
        const bool inside = g.edge(0) <= e and e <= g.edge(g.size());
        return not inside or edges.contains(ms_of(e));
      }));
}

}  // namespace

TEST_CASE("ColumnGrid covers every window with at most n + 1 columns",
          "[view][column_grid]") {
  SplitMix rng{2026};
  // Short windows near 1970, on both sides of it.
  for (int k = 0; k < 1'000; ++k) {
    check_grid(seeded_window(rng, -100'000, 100'000, 10'000),
               view::Columns::clamped(1 + rng.below(3'000)));
  }
  // Chart windows: an hour to 146 years of milliseconds, 1960 to 2100.
  constexpr std::int64_t y1960 = -315'619'200'000;
  constexpr std::int64_t y2100 = 4'102'444'800'000;
  for (int k = 0; k < 1'000; ++k) {
    check_grid(
        seeded_window(rng, y1960, y2100, 4'607'337'600'000),
        view::Columns::clamped(1 + rng.below(k % 10 == 0 ? 65'536 : 4'000)));
  }
  // Anywhere in Time, at any span, and at both of its ends.
  for (int k = 0; k < 1'000; ++k) {
    const std::uint64_t max_span = std::uint64_t{1} << rng.below(64);
    check_grid(
        seeded_window(rng, int64_min, int64_max, max_span),
        view::Columns::clamped(1 + rng.below(k % 10 == 0 ? 65'536 : 4'000)));
  }
  for (const std::size_t n : {1U, 2U, 3U, 2'560U, 65'535U, 65'536U}) {
    const view::Columns c = view::Columns::clamped(n);
    check_grid(*core::TimeRange::make(at(int64_min), at(int64_max)), c);
    check_grid(*core::TimeRange::make(at(int64_min), at(int64_min + 1)), c);
    check_grid(*core::TimeRange::make(at(int64_max - 1), at(int64_max)), c);
    check_grid(*core::TimeRange::make(at(int64_min), at(0)), c);
    check_grid(*core::TimeRange::make(at(-1), at(int64_max)), c);
  }
}

TEST_CASE("ColumnGrid keeps its edges under any pan", "[view][column_grid]") {
  SplitMix rng{1970};
  constexpr std::int64_t year_ms = 31'536'000'000;
  for (int k = 0; k < 200; ++k) {
    const core::TimeRange window =
        seeded_window(rng, -10 * year_ms, 10 * year_ms, 2 * year_ms);
    const view::Columns n = view::Columns::clamped(1 + rng.below(4'000));
    const auto q = view::ColumnGrid::make(window, n).column_duration().count();
    // By whole columns, by part of one, and by a random amount.
    check_pan(window, n, q * rng.between(-50, 50));
    check_pan(window, n, rng.between(-q, q));
    check_pan(window, n, rng.between(-year_ms, year_ms));
  }
}

TEST_CASE("ColumnGrid's sample edges agree with core::index_window",
          "[view][column_grid]") {
  SplitMix rng{7};
  for (int k = 0; k < 50; ++k) {
    const core::TimeSeries series = mov::test::view::seeded_series(
        rng.next(), {.size = 2'000,
                     .levels = 2,
                     .missing_per_mille = 0,
                     .dry_per_mille = 0,
                     .max_step = 1 + static_cast<std::int64_t>(rng.below(100)),
                     .start_ms = rng.between(-10'000, 10'000)});
    const std::span<const core::Time> times = series.times();
    const std::int64_t first = ms_of(times.front());
    const std::int64_t last = ms_of(times.back());
    const core::TimeRange window =
        seeded_window(rng, first - 1'000, last + 1'000,
                      static_cast<std::uint64_t>(last - first + 2'000));
    const view::ColumnGrid g = view::ColumnGrid::make(
        window, view::Columns::clamped(1 + rng.below(5'000)));
    const std::vector<std::size_t> edges = g.sample_edges(times);
    REQUIRE(edges.size() == g.size() + 1);
    for (std::size_t j = 0; j < g.size(); ++j) {
      REQUIRE(core::Window{.lo = edges[j], .hi = edges[j + 1]} ==
              core::index_window(times, g.column(j)));
    }
  }
}
