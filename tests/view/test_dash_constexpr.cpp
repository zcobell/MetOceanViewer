// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>

#include "mov/view/dash.hpp"

namespace {

using mov::view::dashes_show;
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
}
