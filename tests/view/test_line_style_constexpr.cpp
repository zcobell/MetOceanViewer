// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <catch2/catch_test_macros.hpp>
#include <optional>

#include "mov/view/line_style.hpp"
#include "mov/view/series_display.hpp"

namespace {

using mov::view::line_style_at;
using mov::view::LinePattern;
using mov::view::LineStyle;
using mov::view::pattern_of;
using mov::view::SeriesRole;

}  // namespace

TEST_CASE("A layer's lines have the pattern of its style",
          "[view][line_style]") {
  STATIC_REQUIRE(pattern_of(SeriesRole::observed, LineStyle::solid) ==
                 LinePattern::solid);
  STATIC_REQUIRE(pattern_of(SeriesRole::other, LineStyle::long_dashes) ==
                 LinePattern::long_dashes);
  STATIC_REQUIRE(pattern_of(SeriesRole::residual, LineStyle::dotted) ==
                 LinePattern::dotted);
}

TEST_CASE("A prediction is in short dashes, and nothing else is",
          "[view][line_style]") {
  STATIC_REQUIRE(pattern_of(SeriesRole::predicted, LineStyle::solid) ==
                 LinePattern::short_dashes);
  STATIC_REQUIRE(pattern_of(SeriesRole::predicted, LineStyle::dotted) ==
                 LinePattern::short_dashes);
}

TEST_CASE("The menu's rows are the styles", "[view][line_style]") {
  STATIC_REQUIRE(line_style_at(0) == LineStyle::solid);
  STATIC_REQUIRE(line_style_at(1) == LineStyle::long_dashes);
  STATIC_REQUIRE(line_style_at(2) == LineStyle::dotted);
  STATIC_REQUIRE(line_style_at(3) == std::nullopt);
}
