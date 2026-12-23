// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// TickSpace and tick_intervals (mov/view/tick_space.hpp): how many tick
// intervals an axis has room for, for any pair of doubles.

#include <catch2/catch_test_macros.hpp>
#include <limits>

#include "mov/view/tick_space.hpp"

namespace {

namespace view = mov::view;

constexpr double infinity = std::numeric_limits<double>::infinity();
constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();
constexpr double largest = std::numeric_limits<double>::max();
constexpr double denorm_min = std::numeric_limits<double>::denorm_min();

constexpr std::size_t intervals(double extent, double spacing) {
  return view::tick_intervals(
      view::TickSpace{.extent_px = extent, .min_spacing_px = spacing});
}

}  // namespace

TEST_CASE("tick intervals are the spacings that fit in the extent",
          "[view][value_axis]") {
  STATIC_REQUIRE(intervals(100.0, 20.0) == 5);
  STATIC_REQUIRE(intervals(99.9, 20.0) == 4);
  STATIC_REQUIRE(intervals(160.0, 24.0) == 6);
  STATIC_REQUIRE(intervals(10.0, 20.0) == 0);
  STATIC_REQUIRE(intervals(20.0, 20.0) == 1);
}

TEST_CASE("tick intervals are capped", "[view][value_axis]") {
  STATIC_REQUIRE(intervals(1000.0, 1.0) == view::max_tick_intervals);
  STATIC_REQUIRE(intervals(999.0, 1.0) == 999);
  STATIC_REQUIRE(intervals(largest, denorm_min) == view::max_tick_intervals);
  STATIC_REQUIRE(intervals(1e300, 1e-300) == view::max_tick_intervals);
  STATIC_REQUIRE(intervals(denorm_min, largest) == 0);
}

TEST_CASE("tick intervals are the exact floor", "[view][value_axis]") {
  // The rounded quotient of these is 606.0; the exact one is just below.
  STATIC_REQUIRE(intervals(0x1.26b560ef9f98ep+10, 0x1.f1fd42a34571ep+0) == 605);
  STATIC_REQUIRE(intervals(0x1.20a4e9b9affb2p+11, 0x1.7ce42c80e838fp+4) == 96);
  // Subnormal lengths (fuzz_value_ticks found these): 2766 / 3 is 922, but
  // 2766 / 1000 rounds to 3 units, which once counted as room for 1000.
  STATIC_REQUIRE(intervals(2766 * denorm_min, 3 * denorm_min) == 922);
  STATIC_REQUIRE(intervals(3 * denorm_min, 2 * denorm_min) == 1);
  STATIC_REQUIRE(intervals(denorm_min, denorm_min) == 1);
  STATIC_REQUIRE(intervals(1.0, denorm_min) == view::max_tick_intervals);
  STATIC_REQUIRE(intervals(denorm_min, 1.0) == 0);
  STATIC_REQUIRE(intervals(largest, largest) == 1);
  STATIC_REQUIRE(intervals(largest, largest / 1000.0) == 1000);
  STATIC_REQUIRE(intervals(largest, largest / 999.5) == 999);
}

TEST_CASE("no room gives no intervals", "[view][value_axis]") {
  // Before a label is measured, and for any input that is not a length.
  STATIC_REQUIRE(intervals(0.0, 20.0) == 0);
  STATIC_REQUIRE(intervals(100.0, 0.0) == 0);
  STATIC_REQUIRE(intervals(-100.0, 20.0) == 0);
  STATIC_REQUIRE(intervals(100.0, -20.0) == 0);
  STATIC_REQUIRE(intervals(not_a_number, 20.0) == 0);
  STATIC_REQUIRE(intervals(100.0, not_a_number) == 0);
  STATIC_REQUIRE(intervals(infinity, 20.0) == 0);
  STATIC_REQUIRE(intervals(100.0, infinity) == 0);
  STATIC_REQUIRE(intervals(-infinity, -infinity) == 0);
}

TEST_CASE("a TickSpace is a value", "[view][value_axis]") {
  constexpr view::TickSpace a{.extent_px = 100.0, .min_spacing_px = 20.0};
  constexpr view::TickSpace b{.extent_px = 100.0, .min_spacing_px = 24.0};
  STATIC_REQUIRE(a == a);
  STATIC_REQUIRE(not(a == b));
}
