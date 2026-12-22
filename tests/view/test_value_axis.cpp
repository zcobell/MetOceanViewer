// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The value axis (docs/chart-design.md section 5.6): autoscale, PlotRange
// and value_ticks, at ordinary ranges and at the extremes of the double
// range (+-1e308, values near 5e15 with a range near 1, steps near
// 1e-300). Runtime tests: the arithmetic rounds with floor and ceil.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <vector>

#include "mov/core/series_ops.hpp"
#include "mov/view/tick_space.hpp"
#include "mov/view/value_axis.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

constexpr double infinity = std::numeric_limits<double>::infinity();
constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();
constexpr double largest = std::numeric_limits<double>::max();
constexpr double lowest = std::numeric_limits<double>::lowest();
constexpr double denorm_min = std::numeric_limits<double>::denorm_min();

std::optional<view::PlotRange> autoscale(double min, double max) {
  return view::autoscale(core::ValueRange{.min = min, .max = max});
}

view::PlotRange range_of(double min, double max) {
  const auto range = autoscale(min, max);
  REQUIRE(range.has_value());
  return range.value_or(view::PlotRange::initial());  // checked above
}

view::TickSpace space(double extent, double spacing) {
  return view::TickSpace{.extent_px = extent, .min_spacing_px = spacing};
}

std::vector<double> values_of(const view::ValueTicks& ticks) {
  std::vector<double> out;
  for (const double v : ticks.values()) {
    out.push_back(v);
  }
  return out;
}

// The distance from x >= 0 to the next double up, computed apart from the
// code under test.
double ulp_of(double x) {
  return x < largest ? std::nextafter(x, infinity) - x
                     : x - std::nextafter(x, 0.0);
}

// PlotRange's documented invariant.
bool is_plot_range(const view::PlotRange& r) {
  const double size = std::max(std::abs(r.min()), std::abs(r.max()));
  return std::isfinite(r.min()) and std::isfinite(r.max()) and
         r.min() < r.max() and r.max() - r.min() > 64.0 * ulp_of(size);
}

// Every documented property of value_ticks over a range and a space.
void check_ticks(const view::PlotRange& range, view::TickSpace s) {
  const view::ValueTicks ticks = view::value_ticks(range, s);
  CAPTURE(range.min(), range.max(), s.extent_px, s.min_spacing_px, ticks.step(),
          ticks.first(), ticks.count());
  REQUIRE(std::isfinite(ticks.step()));
  REQUIRE(ticks.step() > 0.0);
  CHECK(ticks.decimals() >= 0);
  CHECK(ticks.decimals() <= view::max_tick_decimals);
  const std::size_t intervals = view::tick_intervals(s);
  CHECK(ticks.count() <= std::max<std::size_t>(intervals + 1, 3));
  const std::vector<double> values = values_of(ticks);
  REQUIRE(values.size() == ticks.count());
  CHECK(std::ranges::adjacent_find(values, std::ranges::greater_equal{}) ==
        values.end());
  for (const double v : values) {
    CHECK(range.contains(v));
  }
  // Not one more multiple of the step fits at either end.
  const double before = static_cast<double>(ticks.first() - 1) * ticks.step();
  const double after =
      static_cast<double>(ticks.first() +
                          static_cast<std::int64_t>(ticks.count())) *
      ticks.step();
  CHECK(before < range.min());
  CHECK(after > range.max());
}

}  // namespace

TEST_CASE("autoscale pads the visible range by 5 % a side",
          "[view][value_axis]") {
  const view::PlotRange r = range_of(0.0, 10.0);
  CHECK_THAT(r.min(), WithinAbs(-0.5, 1e-12));
  CHECK_THAT(r.max(), WithinAbs(10.5, 1e-12));

  const view::PlotRange negative = range_of(-3.0, -1.0);
  CHECK_THAT(negative.min(), WithinAbs(-3.1, 1e-12));
  CHECK_THAT(negative.max(), WithinAbs(-0.9, 1e-12));
  CHECK(is_plot_range(r));
  CHECK(is_plot_range(negative));
}

TEST_CASE("autoscale has nothing to show for nothing visible",
          "[view][value_axis]") {
  // An all-Missing window: the surface keeps its last range.
  CHECK_FALSE(view::autoscale(std::nullopt).has_value());
  CHECK(view::autoscale(std::nullopt).value_or(view::PlotRange::initial()) ==
        view::PlotRange::initial());
  CHECK(view::PlotRange::initial().min() == 0.0);
  CHECK(view::PlotRange::initial().max() == 1.0);
}

TEST_CASE("autoscale rejects ranges that are not finite or inverted",
          "[view][value_axis]") {
  CHECK_FALSE(autoscale(not_a_number, 1.0).has_value());
  CHECK_FALSE(autoscale(0.0, not_a_number).has_value());
  CHECK_FALSE(autoscale(-infinity, 1.0).has_value());
  CHECK_FALSE(autoscale(0.0, infinity).has_value());
  CHECK_FALSE(autoscale(-infinity, infinity).has_value());
  CHECK_FALSE(autoscale(2.0, 1.0).has_value());
}

TEST_CASE("autoscale widens a flat range to its order of magnitude",
          "[view][value_axis]") {
  const view::PlotRange level = range_of(1.23, 1.23);
  CHECK_THAT(level.min(), WithinAbs(0.23, 1e-12));
  CHECK_THAT(level.max(), WithinAbs(2.23, 1e-12));

  const view::PlotRange calm = range_of(0.0, 0.0);
  CHECK(calm.min() == -1.0);
  CHECK(calm.max() == 1.0);

  const view::PlotRange below = range_of(-5.0, -5.0);
  CHECK(below.min() == -6.0);
  CHECK(below.max() == -4.0);

  const view::PlotRange thousands = range_of(4321.0, 4321.0);
  CHECK(thousands.min() == 3321.0);
  CHECK(thousands.max() == 5321.0);

  const view::PlotRange small = range_of(0.042, 0.042);
  CHECK_THAT(small.min(), WithinAbs(0.032, 1e-15));
  CHECK_THAT(small.max(), WithinAbs(0.052, 1e-15));
  for (const auto& r : {level, calm, below, thousands, small}) {
    CHECK(is_plot_range(r));
  }
}

TEST_CASE("autoscale widens a range narrower than the ulp floor",
          "[view][value_axis]") {
  // 5e15 +- 1 is 2 wide, under 64 ulps (ulp(5e15) = 1): near-flat.
  const view::PlotRange r = range_of(5e15 - 1.0, 5e15 + 1.0);
  CHECK(r.min() == 4e15);
  CHECK(r.max() == 6e15);
  CHECK(is_plot_range(r));

  // A range just past the floor keeps its own padding.
  const view::PlotRange kept = range_of(5e15, 5e15 + 100.0);
  CHECK(kept.min() < 5e15);
  CHECK(kept.max() > 5e15 + 100.0);
  CHECK(kept.max() - kept.min() < 200.0);
  CHECK(is_plot_range(kept));
}

TEST_CASE("autoscale stays finite at the ends of the double range",
          "[view][value_axis]") {
  const view::PlotRange wide = range_of(-1e308, 1e308);
  CHECK_THAT(wide.min(), WithinRel(-1.1e308, 1e-12));
  CHECK_THAT(wide.max(), WithinRel(1.1e308, 1e-12));

  // Padding past the largest double stops at it.
  const view::PlotRange everything = range_of(lowest, largest);
  CHECK(everything.min() == lowest);
  CHECK(everything.max() == largest);

  const view::PlotRange top = range_of(largest, largest);
  CHECK(top.max() == largest);
  CHECK_THAT(top.min(), WithinRel(largest - 1e308, 1e-12));

  const view::PlotRange bottom = range_of(lowest, lowest);
  CHECK(bottom.min() == lowest);
  CHECK_THAT(bottom.max(), WithinRel(lowest + 1e308, 1e-12));

  for (const auto& r : {wide, everything, top, bottom}) {
    CHECK(is_plot_range(r));
  }
}

TEST_CASE("autoscale handles the smallest magnitudes", "[view][value_axis]") {
  // Plus or minus 1e-300, to within the rounding of a computed power.
  const view::PlotRange tiny = range_of(1e-300, 1e-300);
  CHECK(tiny.contains(1e-300));
  CHECK(tiny.max() - tiny.min() > 1e-300);
  CHECK(tiny.max() - tiny.min() < 3e-300);

  const view::PlotRange subnormal = range_of(denorm_min, denorm_min);
  CHECK(subnormal.contains(denorm_min));

  const view::PlotRange straddle = range_of(-denorm_min, denorm_min);
  CHECK(straddle.min() == -1.0);
  CHECK(straddle.max() == 1.0);

  const view::PlotRange narrow = range_of(1e-300, 2e-300);
  CHECK(narrow.contains(1e-300));
  CHECK(narrow.contains(2e-300));
  for (const auto& r : {tiny, subnormal, straddle, narrow}) {
    CHECK(is_plot_range(r));
  }
}

TEST_CASE("fraction_of places a value on the axis", "[view][value_axis]") {
  const view::PlotRange r = view::PlotRange::initial();
  CHECK(r.fraction_of(0.0) == 0.0);
  CHECK(r.fraction_of(0.25) == 0.25);
  CHECK(r.fraction_of(1.0) == 1.0);
  CHECK(r.fraction_of(2.0) == 2.0);
  CHECK(std::isnan(r.fraction_of(not_a_number)));

  // From the lowest double to the largest, where max - min overflows.
  const view::PlotRange everything = range_of(lowest, largest);
  CHECK(everything.fraction_of(0.0) == 0.5);
  CHECK(everything.fraction_of(largest) == 1.0);
  CHECK(everything.fraction_of(lowest) == 0.0);

  CHECK(r.contains(0.0));
  CHECK(r.contains(1.0));
  CHECK_FALSE(r.contains(1.5));
  CHECK_FALSE(r.contains(not_a_number));
}

TEST_CASE("value_ticks takes the smallest step that leaves room",
          "[view][value_axis]") {
  const view::PlotRange r = range_of(0.0, 10.0);  // [-0.5, 10.5]

  // 11 intervals: a step of 1 spans 12, 2 spans 7.
  const view::ValueTicks twos = view::value_ticks(r, space(110.0, 10.0));
  CHECK(twos.step() == 2.0);
  CHECK(twos.first() == 0);
  CHECK(twos.count() == 6);
  CHECK(twos.decimals() == 0);
  CHECK(values_of(twos) == std::vector{0.0, 2.0, 4.0, 6.0, 8.0, 10.0});

  // 6 intervals: 2 spans 7, 2.5 spans 6.
  const view::ValueTicks quarters = view::value_ticks(r, space(60.0, 10.0));
  CHECK(quarters.step() == 2.5);
  CHECK(quarters.decimals() == 1);
  CHECK(values_of(quarters) == std::vector{0.0, 2.5, 5.0, 7.5, 10.0});

  // 5 intervals: 2.5 spans 6, 5 spans 4.
  const view::ValueTicks fives = view::value_ticks(r, space(50.0, 10.0));
  CHECK(fives.step() == 5.0);
  CHECK(values_of(fives) == std::vector{0.0, 5.0, 10.0});

  for (const double extent : {50.0, 60.0, 110.0, 1000.0, 10000.0}) {
    check_ticks(r, space(extent, 10.0));
  }
}

TEST_CASE("value_ticks below one take decimals from the step",
          "[view][value_axis]") {
  const view::PlotRange r = range_of(0.0, 1.0);  // [-0.05, 1.05]
  const view::ValueTicks tenths = view::value_ticks(r, space(110.0, 10.0));
  CHECK_THAT(tenths.step(), WithinRel(0.2, 1e-15));
  CHECK(tenths.decimals() == 1);
  CHECK(tenths.count() == 6);
  CHECK(view::value_decimals(tenths) == 2);

  const view::ValueTicks quarters = view::value_ticks(r, space(60.0, 10.0));
  CHECK_THAT(quarters.step(), WithinRel(0.25, 1e-15));
  CHECK(quarters.decimals() == 2);
  CHECK(view::value_decimals(quarters) == 3);

  const view::PlotRange milli = range_of(0.0, 0.01);
  const view::ValueTicks fine = view::value_ticks(milli, space(110.0, 10.0));
  CHECK_THAT(fine.step(), WithinRel(0.002, 1e-15));
  CHECK(fine.decimals() == 3);

  // 2.5 x 10 is 25: no extra decimal above one.
  const view::PlotRange hundred = range_of(0.0, 100.0);
  const view::ValueTicks big = view::value_ticks(hundred, space(60.0, 10.0));
  CHECK(big.step() == 25.0);
  CHECK(big.decimals() == 0);
  CHECK(view::value_decimals(big) == 1);
}

TEST_CASE("value_ticks caps the decimals", "[view][value_axis]") {
  // A step near 1e-300 would need 300 decimals.
  const view::PlotRange r = range_of(1e-300, 2e-300);
  const view::ValueTicks ticks = view::value_ticks(r, space(160.0, 20.0));
  CHECK(ticks.step() < 1e-299);
  CHECK(ticks.decimals() == view::max_tick_decimals);
  CHECK(view::value_decimals(ticks) == view::max_value_decimals);
  check_ticks(r, space(160.0, 20.0));
  check_ticks(range_of(0.0, 1e-300), space(160.0, 20.0));
  check_ticks(range_of(denorm_min, denorm_min), space(160.0, 20.0));
  check_ticks(range_of(-1e-310, 1e-310), space(1000.0, 1.0));
}

TEST_CASE("value_ticks near 5e15 keep their ticks distinct",
          "[view][value_axis]") {
  // A range near 1 at 5e15 widens (autoscale), so its ticks are millions.
  const view::PlotRange flat = range_of(5e15 - 1.0, 5e15 + 1.0);
  const view::ValueTicks wide = view::value_ticks(flat, space(1000.0, 1.0));
  CHECK(wide.step() == 2e12);
  CHECK(wide.count() == 1001);
  check_ticks(flat, space(1000.0, 1.0));

  // Just past the floor: the step is at least 4 ulps (4 at 5e15), however
  // much room there is, never a fraction that would collide.
  const view::PlotRange kept = range_of(5e15, 5e15 + 100.0);
  const view::ValueTicks ticks = view::value_ticks(kept, space(1000.0, 1.0));
  CHECK(ticks.step() == 5.0);
  check_ticks(kept, space(1000.0, 1.0));
  check_ticks(kept, space(100.0, 20.0));
}

TEST_CASE("value_ticks at +-1e308", "[view][value_axis]") {
  const view::PlotRange everything = range_of(lowest, largest);
  const view::ValueTicks ticks =
      view::value_ticks(everything, space(100.0, 20.0));
  CHECK_THAT(ticks.step(), WithinRel(1e308, 1e-12));
  CHECK(ticks.first() == -1);
  CHECK(ticks.count() == 3);
  CHECK(values_of(ticks)[1] == 0.0);
  CHECK(ticks.decimals() == 0);
  for (const double extent : {0.0, 20.0, 40.0, 100.0, 1000.0, 20000.0}) {
    check_ticks(everything, space(extent, 20.0));
  }
  check_ticks(range_of(-1e308, 1e308), space(160.0, 20.0));
  check_ticks(range_of(largest, largest), space(160.0, 20.0));
  check_ticks(range_of(1e307, 1.5e308), space(1000.0, 1.0));
}

TEST_CASE("value_ticks keep a multiple whose product rounds onto an end",
          "[view][value_axis]") {
  // fuzz_value_ticks: the range is [-1.05e308, 5e306] and the step a
  // computed 1e306 (an ulp above). -1.05e308 / step rounds to
  // -104.99999999999999, yet -105 * step rounds onto the minimum: the
  // tick is inside and is drawn.
  const view::PlotRange r = range_of(-1e308, -1.6856014197986936e-308);
  const view::TickSpace s = space(424.50000856816763, 2.0);
  const view::ValueTicks ticks = view::value_ticks(r, s);
  CHECK(ticks.first() == -105);
  CHECK(values_of(ticks).front() == r.min());
  check_ticks(r, s);
}

TEST_CASE("value_ticks with no room gives at most a tick or two",
          "[view][value_axis]") {
  const view::PlotRange r = range_of(0.0, 10.0);  // [-0.5, 10.5]
  for (const view::TickSpace s :
       {space(0.0, 20.0), space(10.0, 20.0), space(not_a_number, 20.0),
        space(100.0, 0.0), space(100.0, infinity), space(-5.0, -5.0)}) {
    const view::ValueTicks ticks = view::value_ticks(r, s);
    // The first step past the magnitude: 20, whose one multiple is 0.
    CHECK(ticks.step() == 20.0);
    CHECK(values_of(ticks) == std::vector{0.0});
    check_ticks(r, s);
  }
  // No multiple of the step inside: no tick at all.
  const view::PlotRange level = range_of(1.23, 1.23);  // [0.23, 2.23]
  const view::ValueTicks none = view::value_ticks(level, space(0.0, 20.0));
  CHECK(none.count() == 0);
  CHECK(values_of(none).empty());
  check_ticks(level, space(0.0, 20.0));
}

TEST_CASE("value_ticks meet the spacing rule when they can",
          "[view][value_axis]") {
  const view::PlotRange r = range_of(-0.12, 1.25);
  for (const double extent : {40.0, 96.0, 160.0, 400.0, 1200.0}) {
    const view::TickSpace s = space(extent, 18.0);
    const view::ValueTicks ticks = view::value_ticks(r, s);
    const double spanned =
        std::ceil(r.max() / ticks.step()) - std::floor(r.min() / ticks.step());
    CHECK(spanned * s.min_spacing_px <= s.extent_px);
    check_ticks(r, s);
  }
}

TEST_CASE("value_ticks hold their bounds over random ranges",
          "[view][value_axis]") {
  // A fixed seed: a failure must reproduce.
  std::seed_seq seed{2026, 12, 21};
  std::mt19937_64 random{seed};
  std::uniform_int_distribution<int> exponent{-320, 307};
  std::uniform_real_distribution<double> mantissa{1.0, 10.0};
  std::bernoulli_distribution negative{0.4};
  std::uniform_real_distribution<double> extent{0.0, 4000.0};
  std::uniform_real_distribution<double> spacing{0.5, 60.0};
  const auto draw = [&] {
    const double v = mantissa(random) * std::pow(10.0, exponent(random));
    return negative(random) ? -v : v;
  };
  for (int i = 0; i < 2000; ++i) {
    const double a = draw();
    // Mostly a nearby second value, sometimes an unrelated one.
    const double b = i % 3 == 0 ? draw() : a * (1.0 + (1e-6 * i));
    const view::PlotRange range = range_of(std::min(a, b), std::max(a, b));
    CHECK(is_plot_range(range));
    CHECK(range.contains(a));
    CHECK(range.contains(b));
    check_ticks(range, space(extent(random), spacing(random)));
  }
}
