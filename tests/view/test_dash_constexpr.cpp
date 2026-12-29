// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>

#include "mov/view/dash.hpp"
#include "mov/view/line_style.hpp"

namespace {

using mov::view::dash_of;
using mov::view::dashes_show;
using mov::view::drawn_pattern;
using mov::view::LinePattern;
using mov::view::SwingTime;
using namespace std::chrono_literals;

constexpr mov::view::DashScale on_screen(double width) {
  return {.width_px = width, .line_px = mov::view::LineWidths{}.other};
}
/// The least swing of a prediction, which is 1.5 px wide.
constexpr double least_swing = 7.5;

}  // namespace

TEST_CASE("Dashes show while swings are far enough apart", "[view][dash]") {
  constexpr SwingTime swing = 1h;
  constexpr double ten_swings = 10 * least_swing;
  STATIC_REQUIRE(dashes_show(swing, 10h, on_screen(ten_swings)));
  STATIC_REQUIRE_FALSE(dashes_show(swing, 10h, on_screen(ten_swings - 0.01)));
  STATIC_REQUIRE_FALSE(dashes_show(swing, 10h + 1ms, on_screen(ten_swings)));
  // Wider or closer in: still dashed.
  STATIC_REQUIRE(dashes_show(swing, 10h, on_screen(1000.0)));
  STATIC_REQUIRE(dashes_show(swing, 1h, on_screen(ten_swings)));
  // An image of three dots a pixel answers as the screen does.
  constexpr double line = 3 * mov::view::LineWidths{}.other;
  STATIC_REQUIRE(
      dashes_show(swing, 10h, {.width_px = 3 * ten_swings, .line_px = line}));
  STATIC_REQUIRE_FALSE(
      dashes_show(swing, 11h, {.width_px = 3 * ten_swings, .line_px = line}));
}

TEST_CASE("A line without swings keeps its dashes", "[view][dash]") {
  STATIC_REQUIRE(dashes_show(std::nullopt, 24h * 365, on_screen(1.0)));
  STATIC_REQUIRE(drawn_pattern(LinePattern::long_dashes, std::nullopt,
                               24h * 365,
                               on_screen(1.0)) == LinePattern::long_dashes);
}

TEST_CASE("A line too dense for its pattern is solid", "[view][dash]") {
  // One swing in a plot as wide as `width`.
  constexpr auto drawn = [](LinePattern pattern, double width) {
    return drawn_pattern(pattern, SwingTime{1h}, 1h, on_screen(width));
  };
  // The prediction's limit is the rule's, as it was.
  STATIC_REQUIRE(drawn(LinePattern::short_dashes, least_swing) ==
                 LinePattern::short_dashes);
  STATIC_REQUIRE(drawn(LinePattern::short_dashes, least_swing - 0.01) ==
                 LinePattern::solid);
  // The long dashes' is as much wider as their period is longer: 13 widths, not
  // 7.
  constexpr double wide = least_swing * 13.0 / 7.0;
  STATIC_REQUIRE(drawn(LinePattern::long_dashes, wide + 0.01) ==
                 LinePattern::long_dashes);
  STATIC_REQUIRE(drawn(LinePattern::long_dashes, wide - 0.01) ==
                 LinePattern::solid);
  // Dots are closer than dashes, but a band of color shows none.
  STATIC_REQUIRE(drawn(LinePattern::dotted, least_swing) ==
                 LinePattern::dotted);
  STATIC_REQUIRE(drawn(LinePattern::dotted, least_swing - 0.01) ==
                 LinePattern::solid);
  STATIC_REQUIRE(drawn(LinePattern::solid, 1000.0) == LinePattern::solid);
}

TEST_CASE("A wider line needs its swings farther apart", "[view][dash]") {
  // A run's water level is drawn as an observed line is, 2 px wide: its long
  // dashes repeat every 26 px, not 19.5.
  constexpr auto observed = [](LinePattern pattern, double width) {
    return drawn_pattern(
        pattern, SwingTime{1h}, 1h,
        {.width_px = width, .line_px = mov::view::LineWidths{}.observed});
  };
  constexpr double wide = 10.0 * 13.0 / 7.0;
  STATIC_REQUIRE(observed(LinePattern::long_dashes, wide + 0.01) ==
                 LinePattern::long_dashes);
  STATIC_REQUIRE(observed(LinePattern::long_dashes, wide - 0.01) ==
                 LinePattern::solid);
  STATIC_REQUIRE(observed(LinePattern::dotted, 10.0) == LinePattern::dotted);
  STATIC_REQUIRE(observed(LinePattern::dotted, 9.99) == LinePattern::solid);
}

TEST_CASE("Only a solid line has no dash", "[view][dash]") {
  STATIC_REQUIRE_FALSE(dash_of(LinePattern::solid).has_value());
  STATIC_REQUIRE(dash_of(LinePattern::short_dashes) == mov::view::short_dash);
  STATIC_REQUIRE(dash_of(LinePattern::long_dashes).has_value());
  STATIC_REQUIRE(dash_of(LinePattern::dotted).has_value());
}
