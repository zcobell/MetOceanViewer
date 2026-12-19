// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// view::camera_view (docs/gui-design.md section 5.4): the Mercator view, box
// and scale of what the map reports, across the antimeridian and one world
// wide, and the corners it refuses; mercator_at, the pointer on the plane.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cmath>
#include <expected>
#include <limits>
#include <optional>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/view/camera_view.hpp"
#include "mov/view/view_scale.hpp"
#include "view_test_support.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using Catch::Matchers::WithinAbs;
using mov::test::view::px;

core::Location at(double lat, double lon) {
  const auto l = core::Location::make({.lat = lat, .lon = lon});
  REQUIRE(l.has_value());
  return *l;
}

/// The point `p` holds, which must be one.
core::MercatorPoint known(const std::optional<core::MercatorPoint>& p) {
  REQUIRE(p.has_value());
  return p.value_or(core::to_mercator(at(0, 0)));
}

/// The corners of a view `width` x `height` px centered on (x, y) of the
/// Mercator plane at `world_widths_per_pixel`, as the map would report them
/// (longitudes wrapped into [-180, 180]).
view::ViewCorners corners_of(double x, double y, double width, double height,
                             double world_widths_per_pixel) {
  const auto location = [](double mx, double my) {
    mx -= std::floor(mx);
    const auto p =
        core::MercatorPoint::make({.x = mx >= 1.0 ? 0.0 : mx, .y = my});
    REQUIRE(p.has_value());
    return core::from_mercator(*p);
  };
  const double half_w = width * world_widths_per_pixel / 2.0;
  const double half_h = height * world_widths_per_pixel / 2.0;
  return {.north_west = location(x - half_w, y - half_h),
          .south_east = location(x + half_w, y + half_h),
          .width = px(width),
          .height = px(height)};
}

}  // namespace

TEST_CASE("the view of the Gulf coast at zoom 5", "[view][camera]") {
  const double scale = 1.0 / (512.0 * 32.0);
  const auto v = view::camera_view(corners_of(0.27, 0.41, 1600, 1000, scale));
  REQUIRE(v.has_value());
  CHECK_THAT(v->view.center_x, WithinAbs(0.27, 1e-12));
  CHECK_THAT(v->view.center_y, WithinAbs(0.41, 1e-12));
  CHECK_THAT(v->view.width, WithinAbs(1600 * scale, 1e-12));
  CHECK_THAT(v->view.height, WithinAbs(1000 * scale, 1e-12));
  CHECK_THAT(v->scale.world_widths_per_pixel(), WithinAbs(scale, 1e-15));
  CHECK_THAT(v->scale.zoom().value(), WithinAbs(5.0, 1e-9));
  CHECK(v->box == *core::MercatorBox::of_view(v->view));
  CHECK(not v->box.crosses_antimeridian());
  CHECK(v->box.contains(core::to_mercator(at(30.4, -87.2))));  // Pensacola
}

TEST_CASE("a view across the antimeridian", "[view][camera]") {
  // Centered just east of it, at about 33.8 N: the west corner is at about
  // 175 E, the east one at about -175.
  const double scale = 1.0 / (512.0 * 64.0);
  const auto v = view::camera_view(corners_of(0.005, 0.4, 800, 600, scale));
  REQUIRE(v.has_value());
  CHECK_THAT(v->view.width, WithinAbs(800 * scale, 1e-12));
  CHECK(v->box.crosses_antimeridian());
  CHECK(v->box.contains(core::to_mercator(at(33.8, 179.9))));
  CHECK(v->box.contains(core::to_mercator(at(33.8, -179.9))));
  CHECK(not v->box.contains(core::to_mercator(at(33.8, 0))));
}

TEST_CASE("a view one world wide", "[view][camera]") {
  // Its corners have the same longitude: the aspect says the span is a
  // whole world, not nothing.
  const double scale = 1.0 / 1024.0;
  const auto whole = view::camera_view(corners_of(0.5, 0.5, 1024, 1024, scale));
  REQUIRE(whole.has_value());
  CHECK_THAT(whole->view.width, WithinAbs(1.0, 1e-12));
  CHECK(whole->box.spans_world());
  // Wider than the world, as long as the corners are on it.
  const auto wider = view::camera_view(corners_of(0.5, 0.5, 2560, 1024, scale));
  REQUIRE(wider.has_value());
  CHECK_THAT(wider->view.width, WithinAbs(2.5, 1e-9));
  CHECK(wider->box.spans_world());
}

TEST_CASE("corners that make no view", "[view][camera]") {
  const view::ViewCorners good = corners_of(0.27, 0.41, 1600, 1000, 1e-5);
  auto no_width = good;
  no_width.width = px(0);
  CHECK(view::camera_view(no_width) ==
        std::unexpected{view::CameraViewError::empty});
  auto no_height = good;
  no_height.height = px(0);
  CHECK(view::camera_view(no_height) ==
        std::unexpected{view::CameraViewError::empty});
  // The same point twice: no Mercator width.
  auto point = good;
  point.south_east = point.north_west;
  CHECK(view::camera_view(point) ==
        std::unexpected{view::CameraViewError::empty});
  auto reversed = good;
  reversed.north_west = good.south_east;
  reversed.south_east = good.north_west;
  CHECK(view::camera_view(reversed) ==
        std::unexpected{view::CameraViewError::corners_reversed});
}

TEST_CASE("the pointer on the Mercator plane", "[view][camera]") {
  const double scale = 1.0 / (512.0 * 256.0);  // style zoom 8
  const auto v = view::camera_view(corners_of(0.27, 0.41, 800, 600, scale));
  REQUIRE(v.has_value());
  const auto at_pixel = [&v](double x, double y) {
    return view::mercator_at(*v, {.x = x, .y = y});
  };

  // The centre pixel is the view's centre; a pixel right and down is one
  // scale further on each axis.
  const core::MercatorPoint centre = known(at_pixel(400, 300));
  CHECK_THAT(centre.x(), WithinAbs(0.27, 1e-12));
  CHECK_THAT(centre.y(), WithinAbs(0.41, 1e-12));
  const core::MercatorPoint corner = known(at_pixel(0, 0));
  CHECK_THAT(corner.x(), WithinAbs(0.27 - (400 * scale), 1e-12));
  CHECK_THAT(corner.y(), WithinAbs(0.41 - (300 * scale), 1e-12));
  // Off the map's item (a pointer outside it) is still on the plane.
  const core::MercatorPoint outside = known(at_pixel(-10, 610));
  CHECK_THAT(outside.x(), WithinAbs(0.27 - (410 * scale), 1e-12));
  CHECK_THAT(outside.y(), WithinAbs(0.41 + (310 * scale), 1e-12));

  CHECK(not at_pixel(std::nan(""), 0).has_value());
  CHECK(not at_pixel(0, std::numeric_limits<double>::infinity()).has_value());
}

TEST_CASE("the pointer across the antimeridian and past the poles",
          "[view][camera]") {
  const double scale = 1.0 / (512.0 * 16.0);  // style zoom 4
  // Centred on the antimeridian: west of the centre is x near 1, east of it
  // x near 0.
  const auto across = view::camera_view(corners_of(0.0, 0.4, 800, 600, scale));
  REQUIRE(across.has_value());
  const core::MercatorPoint west =
      known(view::mercator_at(*across, {.x = 300, .y = 300}));
  const core::MercatorPoint east =
      known(view::mercator_at(*across, {.x = 500, .y = 300}));
  CHECK_THAT(west.x(), WithinAbs(1.0 - (100 * scale), 1e-12));
  CHECK_THAT(east.x(), WithinAbs(100 * scale, 1e-12));

  // A view whose top is near the world's north edge: a pointer above the
  // map, beyond that edge, is on nothing.
  const auto north = view::camera_view(corners_of(0.5, 0.04, 800, 600, scale));
  REQUIRE(north.has_value());
  CHECK(view::mercator_at(*north, {.x = 400, .y = 0}).has_value());
  CHECK(not view::mercator_at(*north, {.x = 400, .y = -50}).has_value());
}
