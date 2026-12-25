// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The value axis (docs/chart-design.md section 5.6): autoscale, PlotRange
// and value_ticks, at ordinary ranges and at the extremes of the double
// range (+-1e308, values near 5e15 with a range near 1, steps near
// 1e-300). Runtime tests: the arithmetic rounds with floor and ceil.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <ranges>
#include <string>
#include <variant>
#include <vector>

#include "mov/core/series_ops.hpp"
#include "mov/core/to_vector.hpp"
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
  return core::to_vector(ticks.values());
}

std::vector<std::string> labels_of(const view::ValueTicks& ticks) {
  return core::to_vector(ticks.values() |
                         std::views::transform([&ticks](double v) {
                           return view::reference_label(v, ticks.notation());
                         }));
}

view::LabelNotation fixed(int decimals) {
  return view::FixedNotation{.decimals = decimals};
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

// m x 10^k for m in {1, 2, 2.5, 5}, to within the rounding of a computed
// power (checked where powers of ten are normal doubles).
bool is_ladder_step(double step) {
  if (step < 1e-290) {
    return true;
  }
  const double k = std::floor(std::log10(step));
  const double m = step / std::pow(10.0, k);
  return std::ranges::any_of(
      std::array{1.0, 2.0, 2.5, 5.0, 10.0},
      [m](double c) { return std::abs(m - c) <= 1e-9 * c; });
}

// Whether adjacent ticks are at least min_spacing_px apart on screen,
// compared as fractions of the axis: those stay normal doubles where a
// subnormal extent would round pixel positions to whole units. A tick is
// its multiple of the step rounded to a double, so a gap may fall short by
// two ulps of the range's magnitude (8 % of a 12-ulp step near -1e308; a
// few 1e-16 of a gap at ordinary magnitudes), plus fraction_of's own
// rounding.
bool gaps_leave_room(const view::PlotRange& r, view::TickSpace space,
                     const std::vector<double>& values) {
  const double room = space.min_spacing_px / space.extent_px;
  const double size = std::max(std::abs(r.min()), std::abs(r.max()));
  const double half_width = (r.max() / 2.0) - (r.min() / 2.0);
  const double slack = (ulp_of(size) / half_width) +
                       (8.0 * std::numeric_limits<double>::epsilon());
  const auto at = values | std::views::transform(
                               [&r](double v) { return r.fraction_of(v); });
  return std::ranges::adjacent_find(at, [room, slack](double a, double b) {
           return b - a < room - slack;
         }) == at.end();
}

// Every documented property of value_ticks over a range and a space.
void check_ticks(const view::PlotRange& range, view::TickSpace s) {
  const view::ValueTicks ticks = view::value_ticks(range, s);
  CAPTURE(range.min(), range.max(), s.extent_px, s.min_spacing_px, ticks.step(),
          ticks.first(), ticks.count());
  REQUIRE(std::isfinite(ticks.step()));
  REQUIRE(ticks.step() > 0.0);
  CHECK(is_ladder_step(ticks.step()));
  const std::size_t intervals = view::tick_intervals(s);
  CHECK(ticks.count() <= std::max<std::size_t>(intervals + 1, 3));
  const std::vector<double> values = values_of(ticks);
  REQUIRE(values.size() == ticks.count());
  CHECK(std::ranges::adjacent_find(values, std::ranges::greater_equal{}) ==
        values.end());
  CHECK(std::ranges::all_of(values,
                            [&range](double v) { return range.contains(v); }));
  // Not one more multiple of the step fits at either end.
  const double before = static_cast<double>(ticks.first() - 1) * ticks.step();
  const double after =
      static_cast<double>(ticks.first() +
                          static_cast<std::int64_t>(ticks.count())) *
      ticks.step();
  CHECK(before < range.min());
  CHECK(after > range.max());
  // Two ticks have their room on screen, but for the widest step there is,
  // 1e308, where a wider one was wanted.
  if (intervals >= 1 and ticks.step() < 0.9e308) {
    CHECK(gaps_leave_room(range, s, values));
  }
  // No two labels read the same.
  const std::vector<std::string> labels = labels_of(ticks);
  CHECK(std::ranges::adjacent_find(labels) == labels.end());
}

// value_ticks' step, found apart from the code under test: the ladder
// enumerated with std::pow, the first candidate of at least 4 ulps that is
// min_spacing wide on screen or passes the magnitude; then, where that has no
// multiple inside and there is room for a label, the widest with one. For
// ordinary magnitudes, where std::pow's powers are within an ulp of the code's.
double brute_force_step(const view::PlotRange& r, view::TickSpace space) {
  const double size = std::max(std::abs(r.min()), std::abs(r.max()));
  const double least = 4.0 * ulp_of(size);
  const bool room = view::tick_intervals(space) >= 1;
  std::vector<double> ladder;
  for (int k = -40; k <= 40; ++k) {
    for (const double m : {1.0, 2.0, 2.5, 5.0}) {
      if (const double s = m * std::pow(10.0, k); s >= least) {
        ladder.push_back(s);
      }
    }
  }
  const auto has_multiple_inside = [&r](double s) {
    const double e = std::ceil(r.min() / s);
    return std::ranges::any_of(std::array{e - 1.0, e, e + 1.0},
                               [&](double i) { return r.contains(i * s); });
  };
  const auto rule = std::ranges::find_if(ladder, [&](double s) {
    const double on_screen = s / (r.max() - r.min()) * space.extent_px;
    return (room and on_screen >= space.min_spacing_px) or s > size;
  });
  REQUIRE(rule != ladder.end());
  if (has_multiple_inside(*rule) or not room) {
    return *rule;
  }
  const auto widest =
      std::ranges::find_if(ladder | std::views::reverse, has_multiple_inside);
  REQUIRE(widest != (ladder | std::views::reverse).end());
  return *widest;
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

TEST_CASE("with_headroom frees the top of the pane",
          "[view][value_axis][chart]") {
  const view::PlotRange range = range_of(-1.0, 1.0);
  // 34 of 136 px: what filled the pane fills its lower three quarters.
  const view::PlotRange raised = view::with_headroom(range, 34.0 / 136.0);
  CHECK(raised.min() == range.min());
  CHECK_THAT(raised.fraction_of(range.max()), WithinRel(0.75, 1e-12));

  // No room asked for, or a pane without a height yet.
  CHECK(view::with_headroom(range, 0.0) == range);
  CHECK(view::with_headroom(range, -0.2) == range);
  CHECK(view::with_headroom(range, infinity) == range);
  CHECK(view::with_headroom(range, not_a_number) == range);
  // At most half of it.
  CHECK_THAT(view::with_headroom(range, 3.0).fraction_of(range.max()),
             WithinRel(0.5, 1e-12));
}

TEST_CASE("with_headroom keeps a PlotRange a PlotRange at the extremes",
          "[view][value_axis][chart]") {
  const view::PlotRange widest = range_of(lowest, largest);
  CHECK(view::with_headroom(widest, 0.5).max() == largest);
  const view::PlotRange high = range_of(0.0, 1e308);
  const view::PlotRange raised = view::with_headroom(high, 0.5);
  CHECK(raised.max() == largest);
  CHECK(raised.fraction_of(largest) == 1.0);

  // Just below 2^53 the doubles are 1 apart and just above it 2: a range 70
  // wide raised by 2 % would be 36 of the coarser steps, under the 64 a
  // PlotRange has.
  const view::PlotRange narrow = range_of(0x1.0p53 - 69.0, 0x1.0p53 - 4.0);
  REQUIRE(narrow.max() < 0x1.0p53);
  CHECK(view::with_headroom(narrow, 0.05) == narrow);
}

TEST_CASE("refined takes the finer of two notations of one kind",
          "[view][value_axis][chart]") {
  using view::FixedNotation;
  using view::LabelNotation;
  using view::ScientificNotation;
  const LabelNotation coarse{FixedNotation{.decimals = 2}};
  const LabelNotation fine{FixedNotation{.decimals = 3}};
  CHECK(view::refined(coarse, fine) == fine);
  CHECK(view::refined(fine, coarse) == fine);

  const LabelNotation tiny{
      ScientificNotation{.exponent = -13, .significant = 3}};
  const LabelNotation huge{
      ScientificNotation{.exponent = 16, .significant = 5}};
  CHECK(view::refined(tiny, huge) ==
        LabelNotation{ScientificNotation{.exponent = -13, .significant = 5}});
  // Of different kinds they do not line up: each keeps its own digits.
  CHECK(view::refined(fine, tiny) == fine);
  CHECK(view::refined(tiny, fine) == tiny);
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

  // The centre of a subnormal flat range is itself, not 0 (a / 2 + b / 2
  // rounds denorm_min / 2 to 0, which would show [-1, 1]).
  const view::PlotRange subnormal = range_of(denorm_min, denorm_min);
  CHECK(subnormal.contains(denorm_min));
  CHECK(subnormal.max() < 1e-300);
  CHECK(subnormal.min() > -1e-300);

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

TEST_CASE("fraction_between divides without overflow", "[view][value_axis]") {
  constexpr double largest = std::numeric_limits<double>::max();
  CHECK(view::fraction_between(3.0, 2.0, 6.0) == 0.25);
  CHECK(view::fraction_between(-2.0, 2.0, 6.0) == -1.0);
  CHECK(view::fraction_between(0.0, -largest, largest) == 0.5);
  CHECK(view::fraction_between(largest, 0.0, 1e-300) ==
        std::numeric_limits<double>::infinity());
  CHECK(std::isnan(view::fraction_between(std::nan(""), 0.0, 1.0)));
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

TEST_CASE("fraction_of stays finite where value - min overflows",
          "[view][value_axis]") {
  // [-1.05e308, 5e306] (the fuzz-found range): its width is finite, but
  // largest - min is not.
  const view::PlotRange r = range_of(-1e308, -1.6856014197986936e-308);
  CHECK(std::isfinite(r.max() - r.min()));
  const double f = r.fraction_of(largest);
  CHECK(std::isfinite(f));
  CHECK_THAT(f, WithinRel((largest - 5e306) / (r.max() - r.min()) + 1.0, 1e-9));
  CHECK(r.fraction_of(r.min()) == 0.0);
  CHECK(r.fraction_of(r.max()) == 1.0);
  // The fraction itself may pass the largest double: a value far outside
  // a narrow range.
  CHECK(std::isinf(view::PlotRange::initial().fraction_of(largest) * 2.0));
}

TEST_CASE("value_ticks takes the smallest step that leaves room",
          "[view][value_axis]") {
  const view::PlotRange r = range_of(0.0, 10.0);  // [-0.5, 10.5]

  // 11 wide: at 100 px a step of 1 is 9.1 px, one of 2 is 18.2 px.
  const view::ValueTicks twos = view::value_ticks(r, space(100.0, 10.0));
  CHECK(twos.step() == 2.0);
  CHECK(twos.first() == 0);
  CHECK(twos.count() == 6);
  CHECK(twos.notation() == fixed(0));
  CHECK(values_of(twos) == std::vector{0.0, 2.0, 4.0, 6.0, 8.0, 10.0});
  CHECK(labels_of(twos) ==
        std::vector<std::string>{"0", "2", "4", "6", "8", "10"});

  // At 50 px 2 is 9.1 px, 2.5 is 11.4 px.
  const view::ValueTicks quarters = view::value_ticks(r, space(50.0, 10.0));
  CHECK(quarters.step() == 2.5);
  CHECK(quarters.notation() == fixed(1));
  CHECK(values_of(quarters) == std::vector{0.0, 2.5, 5.0, 7.5, 10.0});

  // At 40 px 2.5 is 9.1 px, 5 is 18.2 px.
  const view::ValueTicks fives = view::value_ticks(r, space(40.0, 10.0));
  CHECK(fives.step() == 5.0);
  CHECK(values_of(fives) == std::vector{0.0, 5.0, 10.0});

  for (const double extent : {40.0, 50.0, 100.0, 110.0, 1000.0, 10000.0}) {
    check_ticks(r, space(extent, 10.0));
  }
}

TEST_CASE("value_ticks below one take decimals from the step",
          "[view][value_axis]") {
  const view::PlotRange r = range_of(0.0, 1.0);  // [-0.05, 1.05]
  const view::ValueTicks tenths = view::value_ticks(r, space(100.0, 10.0));
  CHECK_THAT(tenths.step(), WithinRel(0.2, 1e-15));
  CHECK(tenths.notation() == fixed(1));
  CHECK(tenths.count() == 6);
  CHECK(labels_of(tenths) ==
        std::vector<std::string>{"0.0", "0.2", "0.4", "0.6", "0.8", "1.0"});
  CHECK(view::value_notation(tenths) == fixed(2));

  const view::ValueTicks quarters = view::value_ticks(r, space(50.0, 10.0));
  CHECK_THAT(quarters.step(), WithinRel(0.25, 1e-15));
  CHECK(quarters.notation() == fixed(2));
  CHECK(view::value_notation(quarters) == fixed(3));

  const view::PlotRange milli = range_of(0.0, 0.01);
  const view::ValueTicks fine = view::value_ticks(milli, space(100.0, 10.0));
  CHECK_THAT(fine.step(), WithinRel(0.002, 1e-15));
  CHECK(fine.notation() == fixed(3));

  // 2.5 x 10 is 25: no extra decimal above one.
  const view::PlotRange hundred = range_of(0.0, 100.0);
  const view::ValueTicks big = view::value_ticks(hundred, space(50.0, 10.0));
  CHECK(big.step() == 25.0);
  CHECK(big.notation() == fixed(0));
  CHECK(view::value_notation(big) == fixed(1));
}

TEST_CASE("value labels switch to scientific below 1e-10",
          "[view][value_axis]") {
  // A residual that agrees to within rounding: distinct ticks that fixed
  // labels with 10 decimals would all print as 0.0000000000.
  const view::PlotRange residual = range_of(1e-13, 3e-13);
  const view::ValueTicks ticks =
      view::value_ticks(residual, space(400.0, 40.0));
  CHECK_THAT(ticks.step(), WithinRel(2.5e-14, 1e-12));
  CHECK(ticks.notation() == view::LabelNotation{view::ScientificNotation{
                                .exponent = -13, .significant = 3}});
  const std::vector<std::string> labels = labels_of(ticks);
  REQUIRE_FALSE(labels.empty());
  CHECK(labels.front() == "1.00e-13");
  CHECK(std::ranges::find(labels, "1.25e-13") != labels.end());
  check_ticks(residual, space(400.0, 40.0));

  // A step of 1e-10 still fits 10 decimals.
  const view::ValueTicks tenth_nano =
      view::value_ticks(range_of(0.0, 1e-9), space(110.0, 10.0));
  CHECK(tenth_nano.notation() == fixed(10));
  CHECK(view::value_notation(tenth_nano) == fixed(view::max_value_decimals));

  // Steps near 1e-300 and in the subnormals.
  const view::PlotRange r = range_of(1e-300, 2e-300);
  const view::ValueTicks deep = view::value_ticks(r, space(160.0, 20.0));
  CHECK(deep.step() < 1e-299);
  CHECK(std::holds_alternative<view::ScientificNotation>(deep.notation()));
  check_ticks(r, space(160.0, 20.0));
  check_ticks(range_of(0.0, 1e-300), space(160.0, 20.0));
  check_ticks(range_of(denorm_min, denorm_min), space(160.0, 20.0));
  check_ticks(range_of(-1e-310, 1e-310), space(1000.0, 1.0));
  check_ticks(range_of(0.0, 1e-11), space(400.0, 40.0));
}

TEST_CASE("value_ticks near 5e15 keep their ticks and labels distinct",
          "[view][value_axis]") {
  // A range near 1 at 5e15 widens (autoscale), so its ticks are millions.
  const view::PlotRange flat = range_of(5e15 - 1.0, 5e15 + 1.0);
  const view::ValueTicks wide = view::value_ticks(flat, space(1000.0, 1.0));
  CHECK(wide.step() == 2e12);
  CHECK(wide.count() == 1001);
  check_ticks(flat, space(1000.0, 1.0));

  // Just past the floor: the step is at least 4 ulps (4 at 5e15), however
  // much room there is, never a fraction that would collide. Past 1e15
  // the labels are scientific, with all 16 digits.
  const view::PlotRange kept = range_of(5e15, 5e15 + 100.0);
  const view::ValueTicks ticks = view::value_ticks(kept, space(1000.0, 1.0));
  CHECK(ticks.step() == 5.0);
  CHECK(ticks.notation() == view::LabelNotation{view::ScientificNotation{
                                .exponent = 15, .significant = 16}});
  const std::vector<std::string> labels = labels_of(ticks);
  CHECK(std::ranges::find(labels, "5.000000000000000e+15") != labels.end());
  CHECK(std::ranges::find(labels, "5.000000000000005e+15") != labels.end());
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
  CHECK(ticks.values()[1] == 0.0);
  // Scientific: fixed would print 309 digits of a computed step's rounding.
  CHECK(labels_of(ticks) ==
        std::vector<std::string>{"-1e+308", "0e+00", "1e+308"});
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
  CHECK(ticks.values().front() == r.min());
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
  // No room for a label, and no multiple of the step inside: no tick.
  const view::PlotRange level = range_of(1.23, 1.23);  // [0.23, 2.23]
  const view::ValueTicks none = view::value_ticks(level, space(0.0, 20.0));
  CHECK(none.count() == 0);
  CHECK(values_of(none).empty());
  check_ticks(level, space(0.0, 20.0));
}

TEST_CASE("value_ticks show one tick where there is room for one label",
          "[view][value_axis]") {
  // [0.23, 2.23]: the step that is 20 of 30 px wide has one multiple inside.
  const view::PlotRange level = range_of(1.23, 1.23);
  const view::TickSpace one_label = space(30.0, 20.0);
  REQUIRE(view::tick_intervals(one_label) == 1);
  const view::ValueTicks ticks = view::value_ticks(level, one_label);
  CHECK(ticks.step() == 2.0);
  CHECK(values_of(ticks) == std::vector{2.0});
  CHECK(labels_of(ticks) == std::vector<std::string>{"2"});
  check_ticks(level, one_label);

  // [1.104, 1.896]: the rule's step, 1, has none; the widest candidate with
  // one is 0.5.
  const view::PlotRange between = range_of(1.14, 1.86);
  const view::TickSpace barely = space(22.0, 20.0);
  const view::ValueTicks half = view::value_ticks(between, barely);
  CHECK(half.step() == 0.5);
  CHECK(values_of(half) == std::vector{1.5});
  check_ticks(between, barely);
}

TEST_CASE("value_ticks leave room on a subnormal axis", "[view][value_axis]") {
  // fuzz_value_ticks' crash: 2766 units of denorm_min with 3.5 units a
  // label. tick_intervals once rounded this to 1000 intervals.
  const view::TickSpace s{.extent_px = 2766 * denorm_min,
                          .min_spacing_px = 2766 * denorm_min / 790.5};
  REQUIRE(view::tick_intervals(s) == 922);
  const view::ValueTicks ticks =
      view::value_ticks(view::PlotRange::initial(), s);
  CHECK(ticks.step() == 0.002);
  check_ticks(view::PlotRange::initial(), s);
}

TEST_CASE("value_ticks a few ulps apart keep their room",
          "[view][value_axis]") {
  // fuzz_value_ticks: 2815 ulps near -1e308 with room for 255 labels. The
  // step is 12.5 ulps, so rounding each tick to a double moves a gap by up
  // to 8 % of a step; the spacing rule still leaves every gap its room
  // less that rounding.
  const auto range = view::autoscale(mov::core::ValueRange{
      .min = -0x1.1ccf385ebc8a0p+1023, .max = -0x1.1ccf385ebbda1p+1023});
  REQUIRE(range.has_value());
  const view::TickSpace s{.extent_px = 0x1.e300014c8cb23p-429,
                          .min_spacing_px = 0x1.e300014c8cb23p-429 / 255.5};
  REQUIRE(view::tick_intervals(s) == 255);
  const view::ValueTicks ticks =
      view::value_ticks(range.value_or(view::PlotRange::initial()), s);
  CHECK(ticks.step() < 16.0 * ulp_of(1e308));
  check_ticks(range.value_or(view::PlotRange::initial()), s);
}

TEST_CASE("value_ticks do not count the intervals that the ends cut",
          "[view][value_axis]") {
  // Three days at Pensacola: [-0.3015, 0.8315] on 140 px. A step of 0.2 is
  // 24.7 px wide, though the range touches seven of its intervals and has
  // room for five.
  const view::PlotRange level = range_of(-0.25, 0.78);
  const view::ValueTicks ticks = view::value_ticks(level, space(140.0, 24.0));
  CHECK_THAT(ticks.step(), WithinRel(0.2, 1e-15));
  CHECK(ticks.count() == 6);
  // Its residual on 96 px.
  const view::ValueTicks residual =
      view::value_ticks(range_of(-0.12, 0.17), space(96.0, 24.0));
  CHECK_THAT(residual.step(), WithinRel(0.1, 1e-15));
  CHECK(residual.count() == 3);
}

TEST_CASE("value_ticks meet the spacing rule when they can",
          "[view][value_axis]") {
  const view::PlotRange r = range_of(-0.12, 1.25);
  for (const double extent : {40.0, 96.0, 160.0, 400.0, 1200.0}) {
    check_ticks(r, space(extent, 18.0));
  }
}

TEST_CASE("reference_label writes the notation", "[view][value_axis]") {
  CHECK(view::reference_label(0.25, fixed(2)) == "0.25");
  CHECK(view::reference_label(-3.0, fixed(0)) == "-3");
  CHECK(view::reference_label(
            1.25e-13, view::ScientificNotation{
                          .exponent = -13, .significant = 3}) == "1.25e-13");
  CHECK(view::reference_label(
            1e308, view::ScientificNotation{.exponent = 308,
                                            .significant = 1}) == "1e+308");
}

TEST_CASE("value_notation gives the readout one digit more",
          "[view][value_axis]") {
  const view::ValueTicks units =
      view::value_ticks(range_of(0.0, 10.0), space(110.0, 10.0));
  CHECK(view::value_notation(units) == fixed(1));
  const view::ValueTicks kept =
      view::value_ticks(range_of(5e15, 5e15 + 100.0), space(1000.0, 1.0));
  CHECK(view::value_notation(kept) ==
        view::LabelNotation{
            view::ScientificNotation{.exponent = 15, .significant = 17}});
  const view::ValueTicks everything =
      view::value_ticks(range_of(lowest, largest), space(100.0, 20.0));
  CHECK(view::value_notation(everything) ==
        view::LabelNotation{
            view::ScientificNotation{.exponent = 308, .significant = 2}});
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

TEST_CASE("value_ticks take the smallest step, by brute force",
          "[view][value_axis]") {
  // Ordinary magnitudes, where the brute force's std::pow ladder matches
  // the code's computed one; a fixed seed.
  std::seed_seq seed{2026, 12, 22};
  std::mt19937_64 random{seed};
  std::uniform_real_distribution<double> magnitude{-6.0, 6.0};
  std::uniform_real_distribution<double> share{0.0, 1.0};
  std::bernoulli_distribution negative{0.3};
  std::uniform_int_distribution<int> intervals{0, 40};
  for (int i = 0; i < 3000; ++i) {
    const double a =
        (negative(random) ? -1.0 : 1.0) * std::pow(10.0, magnitude(random));
    const double b =
        a + (std::abs(a) * share(random) * (i % 2 == 0 ? 1.0 : 1e-3));
    const view::PlotRange range = range_of(a, b);
    const auto n = static_cast<std::size_t>(intervals(random));
    const view::TickSpace s = space(static_cast<double>(n) * 20.0 + 10.0, 20.0);
    REQUIRE(view::tick_intervals(s) == n);
    CAPTURE(a, b, n);
    CHECK_THAT(view::value_ticks(range, s).step(),
               WithinRel(brute_force_step(range, s), 1e-12));
    check_ticks(range, s);
  }
}
