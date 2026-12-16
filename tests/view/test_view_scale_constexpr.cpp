// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Pixels, StyleZoom and ViewScale (mov/view/view_scale.hpp); the zoom a
// scale derives is in test_view_scale.cpp (std::log2 is not constexpr).

#include <catch2/catch_test_macros.hpp>
#include <compare>
#include <concepts>
#include <limits>

#include "mov/core/mercator.hpp"
#include "mov/view/view_scale.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;

constexpr view::Pixels px(double v) { return *view::Pixels::make(v); }
constexpr view::StyleZoom z(double v) { return *view::StyleZoom::make(v); }

}  // namespace

TEST_CASE("Pixels are finite and not negative", "[view][view_scale]") {
  constexpr double inf = std::numeric_limits<double>::infinity();
  STATIC_REQUIRE(view::Pixels::make(0.0)->value() == 0.0);
  STATIC_REQUIRE(view::Pixels::make(8.0)->value() == 8.0);
  STATIC_REQUIRE(view::Pixels::make(-1.0).error() ==
                 view::PixelsError::negative);
  STATIC_REQUIRE(view::Pixels::make(inf).error() ==
                 view::PixelsError::not_finite);
  STATIC_REQUIRE(
      view::Pixels::make(std::numeric_limits<double>::quiet_NaN()).error() ==
      view::PixelsError::not_finite);
  STATIC_REQUIRE(px(-0.0) == px(0.0));
  STATIC_REQUIRE(px(1) < px(2));
  STATIC_REQUIRE(px(2) > px(1));
  STATIC_REQUIRE(std::is_eq(px(2) <=> px(2)));
  // Finite and never -0.0, so equal values are substitutable.
  STATIC_REQUIRE(std::same_as<decltype(px(1) <=> px(1)), std::strong_ordering>);
}

TEST_CASE("a StyleZoom is any finite zoom", "[view][view_scale]") {
  STATIC_REQUIRE(view::StyleZoom::make(-3.5)->value() == -3.5);
  STATIC_REQUIRE(view::StyleZoom::make(22.0)->value() == 22.0);
  STATIC_REQUIRE(
      view::StyleZoom::make(-std::numeric_limits<double>::infinity()).error() ==
      view::StyleZoomError::not_finite);
  STATIC_REQUIRE(z(-0.0) == z(0.0));
  STATIC_REQUIRE(z(1) < z(2));
  STATIC_REQUIRE(z(2) > z(1));
  STATIC_REQUIRE(std::is_eq(z(2) <=> z(2)));
  STATIC_REQUIRE(std::same_as<decltype(z(1) <=> z(1)), std::strong_ordering>);
}

TEST_CASE("a ViewScale turns pixels into Mercator distances",
          "[view][view_scale]") {
  STATIC_REQUIRE(view::ViewScale::make(0.0).error() ==
                 view::ViewScaleError::not_positive);
  STATIC_REQUIRE(view::ViewScale::make(-1e-6).error() ==
                 view::ViewScaleError::not_positive);
  STATIC_REQUIRE(
      view::ViewScale::make(std::numeric_limits<double>::infinity()).error() ==
      view::ViewScaleError::not_finite);
  // A view 1600 px wide showing a quarter of the world.
  constexpr core::MercatorView quarter{
      .center_x = 0.5, .center_y = 0.5, .width = 0.25, .height = 0.15};
  constexpr auto scale = view::ViewScale::of_view(quarter, px(1600));
  STATIC_REQUIRE(scale->world_widths_per_pixel() == 0.25 / 1600);
  STATIC_REQUIRE(scale->distance_of(px(8)).world_widths() == 8 * 0.25 / 1600);
  STATIC_REQUIRE(view::ViewScale::of_view(quarter, px(0)).error() ==
                 view::ViewScaleError::not_positive);
  constexpr core::MercatorView line{
      .center_x = 0.5, .center_y = 0.5, .width = 0.0, .height = 0.0};
  STATIC_REQUIRE(view::ViewScale::of_view(line, px(100)).error() ==
                 view::ViewScaleError::not_positive);
  // An overflowing product is the largest distance, never infinity.
  constexpr double big = std::numeric_limits<double>::max();
  STATIC_REQUIRE(
      view::ViewScale::make(big)->distance_of(px(big)).world_widths() == big);
  STATIC_REQUIRE(*view::ViewScale::make(1.0) == *view::ViewScale::make(1.0));
}
