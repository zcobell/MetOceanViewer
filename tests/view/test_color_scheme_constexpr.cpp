// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// resolve_dark (mov/view/color_scheme.hpp).

#include <catch2/catch_test_macros.hpp>

#include "mov/view/color_scheme.hpp"

namespace view = mov::view;

TEST_CASE("resolve_dark truth table", "[view][appearance]") {
  using P = view::ThemePreference;
  using S = view::SystemScheme;
  STATIC_REQUIRE(not view::resolve_dark(P::light, S::unknown));
  STATIC_REQUIRE(not view::resolve_dark(P::light, S::light));
  STATIC_REQUIRE(not view::resolve_dark(P::light, S::dark));
  STATIC_REQUIRE(view::resolve_dark(P::dark, S::unknown));
  STATIC_REQUIRE(view::resolve_dark(P::dark, S::light));
  STATIC_REQUIRE(view::resolve_dark(P::dark, S::dark));
  STATIC_REQUIRE(not view::resolve_dark(P::system, S::unknown));
  STATIC_REQUIRE(not view::resolve_dark(P::system, S::light));
  STATIC_REQUIRE(view::resolve_dark(P::system, S::dark));
}
