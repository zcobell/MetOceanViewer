// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A color of the user's own (mov/view/layer_color.hpp).

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <string_view>

#include "mov/view/layer_color.hpp"

namespace view = mov::view;

TEST_CASE("an own color is read from six hexadecimal digits",
          "[view][palette]") {
  CHECK(view::parse_own_color("#1b9e77") ==
        view::OwnColor{.red = 0x1b, .green = 0x9e, .blue = 0x77});
  CHECK(view::parse_own_color("#FF00aA") ==
        view::OwnColor{.red = 0xff, .green = 0, .blue = 0xaa});
  const auto* const other = GENERATE("", "#", "1b9e77", "#1b9e7", "#1b9e777",
                                     "#1b9eg7", "#+1b9e7", "red    ");
  CAPTURE(other);
  CHECK_FALSE(view::parse_own_color(other).has_value());
}

TEST_CASE("an own color is written as it is read", "[view][palette]") {
  const std::string_view text = "#0a00ff";
  CHECK(view::parse_own_color(text).transform(
            [](view::OwnColor c) { return view::to_string(c); }) == text);
}
