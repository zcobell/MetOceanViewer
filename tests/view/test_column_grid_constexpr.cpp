// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// checked_count, Columns and ColumnGrid (mov/view/column_grid.hpp) at
// compile time, and a small MinMaxIndex (mov/view/min_max_index.hpp); the
// properties over random windows and the brute force are in
// test_column_grid.cpp and test_min_max_index.cpp.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "chart_kernel_support.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/column_grid.hpp"
#include "mov/view/min_max_index.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using std::chrono::milliseconds;

constexpr std::int64_t int64_min = std::numeric_limits<std::int64_t>::min();
constexpr std::int64_t int64_max = std::numeric_limits<std::int64_t>::max();

constexpr core::Time at(std::int64_t ms) {
  return core::Time{milliseconds{ms}};
}

constexpr core::TimeRange window(std::int64_t begin, std::int64_t end) {
  return *core::TimeRange::make(at(begin), at(end));
}

/// n columns; the tests pass counts in range, so nothing is clamped.
constexpr view::Columns columns(std::size_t n) {
  return view::Columns::clamped(n);
}

constexpr view::ColumnGrid grid(std::int64_t begin, std::int64_t end,
                                std::size_t n) {
  return view::ColumnGrid::make(window(begin, end), columns(n));
}

constexpr std::int64_t ms_of(core::Time t) {
  return t.time_since_epoch().count();
}

/// Every edge of g in milliseconds.
constexpr std::vector<std::int64_t> edges(const view::ColumnGrid& g) {
  return core::to_vector(
      std::views::iota(std::size_t{0}, g.size() + 1) |
      std::views::transform([&g](std::size_t j) { return ms_of(g.edge(j)); }));
}

}  // namespace

TEST_CASE("checked_count takes the whole part of a count in range",
          "[view][column_grid]") {
  constexpr double inf = std::numeric_limits<double>::infinity();
  constexpr double nan = std::numeric_limits<double>::quiet_NaN();
  STATIC_REQUIRE(view::checked_count(0.0) == std::size_t{0});
  STATIC_REQUIRE(view::checked_count(-0.0) == std::size_t{0});
  STATIC_REQUIRE(view::checked_count(0.99) == std::size_t{0});
  STATIC_REQUIRE(view::checked_count(1.0) == std::size_t{1});
  STATIC_REQUIRE(view::checked_count(2559.5) == std::size_t{2559});
  STATIC_REQUIRE(view::checked_count(0x1p53 - 1.0) ==
                 std::size_t{(std::uint64_t{1} << 53) - 1});
  STATIC_REQUIRE(view::checked_count(0x1p53) == std::nullopt);
  STATIC_REQUIRE(view::checked_count(1e300) == std::nullopt);
  STATIC_REQUIRE(view::checked_count(-1e-300) == std::nullopt);
  STATIC_REQUIRE(view::checked_count(-1.0) == std::nullopt);
  STATIC_REQUIRE(view::checked_count(inf) == std::nullopt);
  STATIC_REQUIRE(view::checked_count(-inf) == std::nullopt);
  STATIC_REQUIRE(view::checked_count(nan) == std::nullopt);
}

TEST_CASE("Columns hold 1 to 65,536", "[view][column_grid]") {
  STATIC_REQUIRE(view::Columns::make(0) == std::nullopt);
  STATIC_REQUIRE(view::Columns::make(1) == view::Columns::clamped(1));
  STATIC_REQUIRE(view::Columns::make(65'536) == view::Columns::clamped(65'536));
  STATIC_REQUIRE(columns(1).count() == 1);
  STATIC_REQUIRE(columns(65'536).count() == 65'536);
  STATIC_REQUIRE(view::Columns::make(65'537) == std::nullopt);
  STATIC_REQUIRE(view::Columns::clamped(0).count() == 1);
  STATIC_REQUIRE(view::Columns::clamped(2'560).count() == 2'560);
  STATIC_REQUIRE(
      view::Columns::clamped(std::numeric_limits<std::size_t>::max()).count() ==
      65'536);
  STATIC_REQUIRE(columns(2) < columns(3));
  STATIC_REQUIRE(view::Columns::make(3) == columns(3));
}

TEST_CASE("ColumnGrid puts its edges at absolute multiples of q",
          "[view][column_grid]") {
  // span 100 over 10 columns: q = 10, window [5, 105) meets [0, 110).
  constexpr view::ColumnGrid g = grid(5, 105, 10);
  STATIC_REQUIRE(g.column_duration() == milliseconds{10});
  STATIC_REQUIRE(g.size() == 11);
  STATIC_REQUIRE(edges(g) == std::vector<std::int64_t>{0, 10, 20, 30, 40, 50,
                                                       60, 70, 80, 90, 100,
                                                       110});
  STATIC_REQUIRE(g.column(0) == window(0, 10));
  STATIC_REQUIRE(g.column(10) == window(100, 110));

  // On the edges: n columns exactly.
  STATIC_REQUIRE(grid(0, 100, 10).size() == 10);
  STATIC_REQUIRE(grid(0, 100, 10).edge(10) == at(100));
}

TEST_CASE("ColumnGrid's q is the ceiling of span / n, at least 1 ms",
          "[view][column_grid]") {
  STATIC_REQUIRE(grid(0, 101, 10).column_duration() == milliseconds{11});
  STATIC_REQUIRE(grid(0, 101, 10).size() == 10);
  // Fewer milliseconds than columns: one per millisecond.
  STATIC_REQUIRE(grid(0, 3, 2'560).column_duration() == milliseconds{1});
  STATIC_REQUIRE(grid(0, 3, 2'560).size() == 3);
  STATIC_REQUIRE(grid(7, 8, 1).size() == 1);
  STATIC_REQUIRE(grid(7, 8, 1).column(0) == window(7, 8));
  // One column: q is the span, so the window meets one or two of them.
  STATIC_REQUIRE(grid(0, 50, 1).size() == 1);
  STATIC_REQUIRE(grid(10, 60, 1).size() == 2);
  STATIC_REQUIRE(edges(grid(10, 60, 1)) ==
                 std::vector<std::int64_t>{0, 50, 100});
}

TEST_CASE("ColumnGrid floors before 1970", "[view][column_grid]") {
  // q = 10: -25 lies in [-30, -20) and 25 in [20, 30).
  constexpr view::ColumnGrid g = grid(-25, 25, 5);
  STATIC_REQUIRE(edges(g) ==
                 std::vector<std::int64_t>{-30, -20, -10, 0, 10, 20, 30});
  STATIC_REQUIRE(edges(grid(-30, -10, 2)) ==
                 std::vector<std::int64_t>{-30, -20, -10});
  STATIC_REQUIRE(edges(grid(-31, -11, 2)) ==
                 std::vector<std::int64_t>{-40, -30, -20, -10});
}

TEST_CASE("ColumnGrid keeps its edges under a pan", "[view][column_grid]") {
  // The same span, panned by a whole column and by part of one: the edges
  // that both grids reach are the same instants.
  STATIC_REQUIRE(edges(grid(5, 105, 10)) ==
                 std::vector<std::int64_t>{0, 10, 20, 30, 40, 50, 60, 70, 80,
                                           90, 100, 110});
  STATIC_REQUIRE(edges(grid(15, 115, 10)) ==
                 std::vector<std::int64_t>{10, 20, 30, 40, 50, 60, 70, 80, 90,
                                           100, 110, 120});
  STATIC_REQUIRE(edges(grid(12, 112, 10)) ==
                 std::vector<std::int64_t>{10, 20, 30, 40, 50, 60, 70, 80, 90,
                                           100, 110, 120});
}

TEST_CASE("ColumnGrid saturates at Time's limits", "[view][column_grid]") {
  // The whole of Time over one column: q = 2^64 - 1 does not fit a
  // duration, and the two columns meet at 0.
  constexpr view::ColumnGrid all_one = grid(int64_min, int64_max, 1);
  STATIC_REQUIRE(all_one.column_duration() == milliseconds::max());
  STATIC_REQUIRE(all_one.size() == 2);
  STATIC_REQUIRE(edges(all_one) ==
                 std::vector<std::int64_t>{int64_min, 0, int64_max});

  // Over two columns q = 2^63, one more than int64_max.
  constexpr view::ColumnGrid all_two = grid(int64_min, int64_max, 2);
  STATIC_REQUIRE(all_two.column_duration() == milliseconds::max());
  STATIC_REQUIRE(edges(all_two) ==
                 std::vector<std::int64_t>{int64_min, 0, int64_max});

  // At 65,536 columns the outer edges fall beyond Time and saturate.
  constexpr view::ColumnGrid all_wide = grid(int64_min, int64_max, 65'536);
  STATIC_REQUIRE(all_wide.size() <= 65'537);
  STATIC_REQUIRE(all_wide.edge(0) == at(int64_min));
  STATIC_REQUIRE(all_wide.edge(all_wide.size()) == at(int64_max));
  STATIC_REQUIRE(all_wide.column(0).begin() == at(int64_min));

  // A short window at each end of Time.
  STATIC_REQUIRE(edges(grid(int64_min, int64_min + 10, 10)) ==
                 std::vector<std::int64_t>{
                     int64_min, int64_min + 1, int64_min + 2, int64_min + 3,
                     int64_min + 4, int64_min + 5, int64_min + 6, int64_min + 7,
                     int64_min + 8, int64_min + 9, int64_min + 10});
  // q = 3: int64_max - 1 is in the column from 3 * 3074457345618258602,
  // and the edge after it is past int64_max.
  constexpr view::ColumnGrid top = grid(int64_max - 5, int64_max, 2);
  STATIC_REQUIRE(top.column_duration() == milliseconds{3});
  STATIC_REQUIRE(top.edge(top.size()) == at(int64_max));
  STATIC_REQUIRE(top.edge(0) <= at(int64_max - 5));
  STATIC_REQUIRE(top.column(0).contains(at(int64_max - 5)));
  STATIC_REQUIRE(top.column(top.size() - 1).contains(at(int64_max - 1)));
}

TEST_CASE("ColumnGrid's sample edges are each edge's lower bound",
          "[view][column_grid]") {
  // q = 10 over [0, 40): samples at 0, 5, 10 and 35; none in [20, 30).
  constexpr std::array times{at(0), at(5), at(10), at(35), at(40)};
  STATIC_REQUIRE(grid(0, 40, 4).sample_edges(times) ==
                 std::vector<std::size_t>{0, 2, 3, 3, 4});
  STATIC_REQUIRE(grid(0, 40, 4).sample_edges({}) ==
                 std::vector<std::size_t>{0, 0, 0, 0, 0});

  // A guess that is wrong both ways: 4 samples in column 0, then 1, then 4.
  constexpr std::array uneven{at(0),  at(2),  at(4),  at(6),  at(15),
                              at(20), at(22), at(24), at(26), at(35)};
  STATIC_REQUIRE(grid(0, 40, 4).sample_edges(uneven) ==
                 std::vector<std::size_t>{0, 4, 5, 9, 10});
}

TEST_CASE("ColumnGrid's sample edges hold at Time's limits",
          "[view][column_grid]") {
  constexpr std::array times{at(int64_min), at(int64_min + 1),
                             at(int64_max - 1)};
  // One column: the edges are int64_min, 0 and int64_max.
  STATIC_REQUIRE(grid(int64_min, int64_max, 1).sample_edges(times) ==
                 std::vector<std::size_t>{0, 2, 3});
  STATIC_REQUIRE(grid(int64_min, int64_max, 2).sample_edges(times) ==
                 std::vector<std::size_t>{0, 2, 3});
  // q = 3 near the top: edges at most int64_max - 5, then 3 on, the last
  // saturated.
  constexpr std::array top{at(int64_max - 5), at(int64_max - 1)};
  constexpr view::ColumnGrid g = grid(int64_max - 5, int64_max, 2);
  STATIC_REQUIRE(g.sample_edges(top).front() == 0);
  STATIC_REQUIRE(g.sample_edges(top).back() == 2);
}

TEST_CASE("MinMaxIndex finds the first extremes at compile time",
          "[view][min_max_index]") {
  constexpr auto query = [](std::vector<double> values, std::size_t lo,
                            std::size_t hi) {
    return view::MinMaxIndex::make(std::move(values))
        .query(core::Window{.lo = lo, .hi = hi});
  };
  STATIC_REQUIRE(query({}, 0, 0) == std::nullopt);
  STATIC_REQUIRE(query({1.0, 2.0}, 1, 1) == std::nullopt);
  STATIC_REQUIRE(query({1.0, 2.0}, 2, 1) == std::nullopt);
  STATIC_REQUIRE(query({3.0, 1.0, 4.0, 1.0, 5.0, 5.0}, 0, 6) ==
                 view::Extrema{.min = 1, .max = 4});
  // hi is cut to the size.
  STATIC_REQUIRE(query({3.0, 1.0, 4.0}, 1, 99) ==
                 view::Extrema{.min = 1, .max = 2});
  // -0.0 and 0.0 are one value: the first is both extremes.
  STATIC_REQUIRE(query({-0.0, 0.0}, 0, 2) == view::Extrema{.min = 0, .max = 0});

  // 40 values: two whole blocks and 8 at the end. The smallest value is at 3
  // and 20 and the largest at 17 and 38: the first of each wins, whichever
  // node holds it. The first three windows reach a whole block; [18, 40) is
  // below linear_below and scanned outright.
  constexpr auto forty = [] {
    std::vector<double> v(40, 0.5);
    v[3] = -1.0;
    v[20] = -1.0;
    v[17] = 2.0;
    v[38] = 2.0;
    return v;
  };
  STATIC_REQUIRE(query(forty(), 0, 40) == view::Extrema{.min = 3, .max = 17});
  STATIC_REQUIRE(query(forty(), 4, 40) == view::Extrema{.min = 20, .max = 17});
  STATIC_REQUIRE(query(forty(), 4, 39) == view::Extrema{.min = 20, .max = 17});
  STATIC_REQUIRE(query(forty(), 18, 40) == view::Extrema{.min = 20, .max = 38});
  STATIC_REQUIRE(view::MinMaxIndex::make(forty()) ==
                 view::MinMaxIndex::make(forty()));
  constexpr view::MinMaxIndex none;
  STATIC_REQUIRE(view::MinMaxIndex::make({}) == none);
  STATIC_REQUIRE(view::MinMaxIndex::make({}).empty());
  STATIC_REQUIRE(view::MinMaxIndex::make({1.0}).size() == 1);
}
