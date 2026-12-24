// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// ViewScale::zoom (docs/gui-design.md section 5.4): the style zoom derived
// from the view, log2(widthPx / (512 * dx)).

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <expected>
#include <limits>

#include "mov/core/mercator.hpp"
#include "mov/view/view_scale.hpp"
#include "view_test_support.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using mov::test::view::px;

double zoom_of(double world_widths_per_pixel) {
  const auto scale = view::ViewScale::make(world_widths_per_pixel);
  REQUIRE(scale.has_value());
  return scale->zoom().value();
}

}  // namespace

TEST_CASE("the style zoom of a view", "[view][view_scale]") {
  // The world 512 px wide is zoom 0; each doubling is one zoom more.
  CHECK(zoom_of(1.0 / 512) == 0.0);
  CHECK(zoom_of(1.0 / (512 * 256)) == 8.0);
  CHECK(zoom_of(1.0 / 256) == -1.0);
  CHECK(mov::test::view::scale_at(12.0).zoom().value() == 12.0);

  // A 1600 px view of a quarter of the world: log2(1600 / 128).
  const core::MercatorView quarter{
      .center_x = 0.5, .center_y = 0.5, .width = 0.25, .height = 0.15};
  const auto scale = view::ViewScale::of_view(quarter, px(1600));
  REQUIRE(scale.has_value());
  // As a sum of logarithms, within an ulp or two of the log of the ratio.
  CHECK(std::abs(scale->zoom().value() - std::log2(12.5)) < 1e-14);
}

TEST_CASE("the style zoom is finite at every scale", "[view][view_scale]") {
  const double largest = zoom_of(std::numeric_limits<double>::denorm_min());
  const double smallest = zoom_of(std::numeric_limits<double>::max());
  CHECK(largest > 1000.0);
  CHECK(smallest < -1000.0);
}

TEST_CASE("zooming in halves the scale a level", "[view][view_scale]") {
  const view::ViewScale at_8 = mov::test::view::scale_at(8.0);
  const auto in = at_8.zoomed_in(2);
  REQUIRE(in.has_value());
  CHECK(in->zoom().value() == 10.0);
  const auto out = at_8.zoomed_in(-8);
  REQUIRE(out.has_value());
  CHECK(out->zoom().value() == 0.0);
  CHECK(at_8.zoomed_in(0) == at_8);
  // Past every map, and nonsense: no scale.
  CHECK(at_8.zoomed_in(2000) ==
        std::unexpected{view::ViewScaleError::not_positive});
  CHECK(at_8.zoomed_in(-2000) ==
        std::unexpected{view::ViewScaleError::not_finite});
  CHECK(at_8.zoomed_in(std::nan("")) ==
        std::unexpected{view::ViewScaleError::not_finite});
}
