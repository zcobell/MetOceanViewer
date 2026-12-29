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
using mov::view::min_dashed_swing_px;
using mov::view::SwingTime;
using namespace std::chrono_literals;

constexpr mov::view::DashScale on_screen(double width) {
  return {.width_px = width, .min_swing_px = min_dashed_swing_px};
}

}  // namespace

TEST_CASE("Dashes show while swings are far enough apart", "[view][dash]") {
  constexpr SwingTime swing = 1h;
  constexpr double ten_swings = 10 * min_dashed_swing_px;
  STATIC_REQUIRE(dashes_show(swing, 10h, on_screen(ten_swings)));
  STATIC_REQUIRE_FALSE(dashes_show(swing, 10h, on_screen(ten_swings - 0.01)));
  STATIC_REQUIRE_FALSE(dashes_show(swing, 10h + 1ms, on_screen(ten_swings)));
  // Wider or closer in: still dashed.
  STATIC_REQUIRE(dashes_show(swing, 10h, on_screen(1000.0)));
  STATIC_REQUIRE(dashes_show(swing, 1h, on_screen(ten_swings)));
  // An image of three dots a pixel answers as the screen does.
  constexpr double min_swing = 3 * min_dashed_swing_px;
  STATIC_REQUIRE(dashes_show(
      swing, 10h, {.width_px = 3 * ten_swings, .min_swing_px = min_swing}));
  STATIC_REQUIRE_FALSE(dashes_show(
      swing, 11h, {.width_px = 3 * ten_swings, .min_swing_px = min_swing}));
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
  STATIC_REQUIRE(drawn(LinePattern::short_dashes, min_dashed_swing_px) ==
                 LinePattern::short_dashes);
  STATIC_REQUIRE(drawn(LinePattern::short_dashes, min_dashed_swing_px - 0.01) ==
                 LinePattern::solid);
  // The long dashes' is as much wider as their period is longer: 13 widths, not
  // 7.
  constexpr double wide = min_dashed_swing_px * 13.0 / 7.0;
  STATIC_REQUIRE(drawn(LinePattern::long_dashes, wide + 0.01) ==
                 LinePattern::long_dashes);
  STATIC_REQUIRE(drawn(LinePattern::long_dashes, wide - 0.01) ==
                 LinePattern::solid);
  // Dots are closer than dashes, but a band of color shows none.
  STATIC_REQUIRE(drawn(LinePattern::dotted, min_dashed_swing_px) ==
                 LinePattern::dotted);
  STATIC_REQUIRE(drawn(LinePattern::dotted, min_dashed_swing_px - 0.01) ==
                 LinePattern::solid);
  STATIC_REQUIRE(drawn(LinePattern::solid, 1000.0) == LinePattern::solid);
}

TEST_CASE("Only a solid line has no dash", "[view][dash]") {
  STATIC_REQUIRE_FALSE(dash_of(LinePattern::solid).has_value());
  STATIC_REQUIRE(dash_of(LinePattern::short_dashes) == mov::view::short_dash);
  STATIC_REQUIRE(dash_of(LinePattern::long_dashes).has_value());
  STATIC_REQUIRE(dash_of(LinePattern::dotted).has_value());
}
