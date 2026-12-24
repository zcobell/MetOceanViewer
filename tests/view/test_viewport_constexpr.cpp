// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The chart's Cursor (mov/view/viewport.hpp): a closed sum of no cursor, a
// pointer at a time and a keyed sample. The Viewport's arithmetic is in
// test_viewport.cpp (runtime: it rounds doubles).

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <variant>

#include "mov/core/time.hpp"
#include "mov/view/viewport.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;

constexpr core::Time at_ms(long long ms) {
  return core::Time{std::chrono::milliseconds{ms}};
}

}  // namespace

TEST_CASE("a cursor starts as no cursor", "[view][viewport]") {
  constexpr view::Cursor cursor{};
  STATIC_REQUIRE(std::holds_alternative<view::NoCursor>(cursor));
  STATIC_REQUIRE(cursor == view::Cursor{view::NoCursor{}});
}

TEST_CASE("cursors compare by kind and place", "[view][viewport]") {
  constexpr view::Cursor pointer{view::PointerAt{.fraction = 0.5}};
  constexpr view::Cursor keyed{view::KeyedAt{.at = at_ms(5)}};
  STATIC_REQUIRE(pointer == view::Cursor{view::PointerAt{.fraction = 0.5}});
  STATIC_REQUIRE(
      not(pointer == view::Cursor{view::PointerAt{.fraction = 0.6}}));
  STATIC_REQUIRE(keyed == view::Cursor{view::KeyedAt{.at = at_ms(5)}});
  STATIC_REQUIRE(not(keyed == view::Cursor{view::KeyedAt{.at = at_ms(4)}}));
  STATIC_REQUIRE(not(pointer == keyed));
  STATIC_REQUIRE(not(keyed == view::Cursor{}));
}

TEST_CASE("the minimum window floor is ten minutes", "[view][viewport]") {
  STATIC_REQUIRE(view::minimum_window_floor == std::chrono::minutes{10});
  STATIC_REQUIRE(view::max_zoom_factor == 1e6);
}
