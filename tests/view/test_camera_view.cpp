// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// view::camera_view (docs/gui-design.md section 5.4): the Mercator view, box
// and scale of what the map reports, across the antimeridian and one world
// wide, and the corners it refuses; mercator_at, the pointer on the plane;
// center_for and nearest_center_for, the center that shows a station in the
// free part of the map (docs/chart-design.md section 7.1).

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

view::ScreenRect rect(double left, double top, double right, double bottom) {
  const auto made = view::ScreenRect::make(
      {.left = left, .top = top, .right = right, .bottom = bottom});
  REQUIRE(made.has_value());
  return *made;
}

/// The view `width` x `height` px centered on `center` at style zoom `zoom`.
view::CameraView looking_at(core::Location center, double zoom, double width,
                            double height) {
  const auto scale = view::ViewScale::make(std::exp2(-zoom) / 512.0);
  REQUIRE(scale.has_value());
  const core::MercatorPoint c = core::to_mercator(center);
  const core::MercatorView shown{
      .center_x = c.x(),
      .center_y = c.y(),
      .width = width * scale->world_widths_per_pixel(),
      .height = height * scale->world_widths_per_pixel()};
  const auto box = core::MercatorBox::of_view(shown);
  REQUIRE(box.has_value());
  return {.view = shown, .box = *box, .scale = *scale};
}

/// Where `station` shows on a map `width` x `height` px centered on
/// `center` at `zoom`: its copy nearest the middle.
view::ScreenPoint place_of(core::Location station, core::Location center,
                           double zoom, double width, double height) {
  const core::MercatorPoint s = core::to_mercator(station);
  const core::MercatorPoint c = core::to_mercator(center);
  const double pixels = 512.0 * std::exp2(zoom);
  return {.x = (width / 2) + (std::remainder(s.x() - c.x(), 1.0) * pixels),
          .y = (height / 2) + ((s.y() - c.y()) * pixels)};
}

/// The free map beside Details at 960 x 600 (docs/chart-design.md 7.1): its
/// middle is (225, 317).
view::ScreenRect beside_details() { return rect(80, 66, 370, 568); }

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

TEST_CASE("a screen rectangle is finite and has an inside", "[view][camera]") {
  using view::ScreenRect;
  using view::ScreenRectError;
  const view::ScreenEdges good{
      .left = 80, .top = 66, .right = 370, .bottom = 568};
  CHECK(ScreenRect::make(good).has_value());
  CHECK(beside_details().middle() == view::ScreenPoint{.x = 225, .y = 317});

  auto narrow = good;
  narrow.right = narrow.left;
  CHECK(ScreenRect::make(narrow) == std::unexpected{ScreenRectError::empty});
  auto upside_down = good;
  upside_down.bottom = 10;
  CHECK(ScreenRect::make(upside_down) ==
        std::unexpected{ScreenRectError::empty});
  for (double view::ScreenEdges::* const edge :
       {&view::ScreenEdges::left, &view::ScreenEdges::top,
        &view::ScreenEdges::right, &view::ScreenEdges::bottom}) {
    auto unknown = good;
    unknown.*edge = std::nan("");
    CHECK(ScreenRect::make(unknown) ==
          std::unexpected{ScreenRectError::not_finite});
  }
}

TEST_CASE("a flight shows the station in the middle of the free map",
          "[view][camera][flight]") {
  const core::Location pensacola = at(30.404, -87.211);
  const view::CameraView home = looking_at(at(34.0, -83.5), 4.1, 960, 600);
  const auto flight = view::ViewScale::make(std::exp2(-9.0) / 512.0);
  REQUIRE(flight.has_value());

  const core::Location center =
      view::center_for(pensacola, beside_details(), home, *flight);
  const view::ScreenPoint place = place_of(pensacola, center, 9, 960, 600);
  CHECK_THAT(place.x, WithinAbs(225, 1e-6));
  CHECK_THAT(place.y, WithinAbs(317, 1e-6));
  // It depends on where the map is only through the map's size.
  const core::Location from_afar =
      view::center_for(pensacola, beside_details(),
                       looking_at(at(-41, 174), 2, 960, 600), *flight);
  CHECK_THAT(from_afar.lat(), WithinAbs(center.lat(), 1e-9));
  CHECK_THAT(from_afar.lon(), WithinAbs(center.lon(), 1e-9));

  // Nothing free: the middle of the map, the station itself.
  const core::Location plain =
      view::center_for(pensacola, std::nullopt, home, *flight);
  CHECK_THAT(plain.lat(), WithinAbs(pensacola.lat(), 1e-9));
  CHECK_THAT(plain.lon(), WithinAbs(pensacola.lon(), 1e-9));
}

TEST_CASE("a flight across the antimeridian", "[view][camera][flight]") {
  // The map's center lies east of the station (the free part is at the
  // left): past the antimeridian for one at 179.99 E.
  const core::Location west_of_it = at(-16.8, 179.99);
  const view::CameraView camera = looking_at(at(-16.8, 179.0), 9, 960, 600);
  const core::Location center =
      view::center_for(west_of_it, beside_details(), camera, camera.scale);
  CHECK(center.lon() < -179.0);
  const view::ScreenPoint place = place_of(west_of_it, center, 9, 960, 600);
  CHECK_THAT(place.x, WithinAbs(225, 1e-6));
  CHECK_THAT(place.y, WithinAbs(317, 1e-6));
}

TEST_CASE("a flight near a pole stops at the world's edge",
          "[view][camera][flight]") {
  const double zoom = 3;
  const view::CameraView camera = looking_at(at(0, 0), zoom, 960, 600);
  const double half_view = 300.0 / (512.0 * std::exp2(zoom));
  for (const double pole : {90.0, -90.0}) {
    INFO("latitude " << pole);
    const core::Location station = at(pole, 25);
    const core::Location center =
        view::center_for(station, beside_details(), camera, camera.scale);
    const double y = core::to_mercator(center).y();
    CHECK_THAT(y, WithinAbs(pole > 0 ? half_view : 1 - half_view, 1e-12));
    // East and west there is no edge.
    const view::ScreenPoint place = place_of(station, center, zoom, 960, 600);
    CHECK_THAT(place.x, WithinAbs(225, 1e-6));
    // The station on the map's own edge, as near as it can come.
    CHECK_THAT(place.y, WithinAbs(pole > 0 ? 0 : 600, 1e-6));
  }
}

TEST_CASE("a flight at the ends of the zoom", "[view][camera][flight]") {
  const core::Location station = at(30.404, -87.211);
  const view::CameraView camera = looking_at(at(34.0, -83.5), 5, 960, 600);
  SECTION("in as far as a map goes, to a fraction of a pixel") {
    const auto in = camera.scale.zoomed_in(19);
    REQUIRE(in.has_value());
    const core::Location center =
        view::center_for(station, beside_details(), camera, *in);
    const view::ScreenPoint place = place_of(station, center, 24, 960, 600);
    CHECK_THAT(place.x, WithinAbs(225, 0.01));
    CHECK_THAT(place.y, WithinAbs(317, 0.01));
  }
  SECTION("a view taller than the world stands on the equator") {
    const auto out = camera.scale.zoomed_in(-5);
    REQUIRE(out.has_value());
    const core::Location center =
        view::center_for(station, beside_details(), camera, *out);
    CHECK_THAT(center.lat(), WithinAbs(0, 1e-9));
    const view::ScreenPoint place = place_of(station, center, 0, 960, 600);
    // 255 px of the 512 px world, the shorter way round.
    CHECK_THAT(place.x, WithinAbs(225, 1e-6));
  }
  SECTION("a scale with the world smaller than a pixel: the station") {
    const auto nonsense =
        view::ViewScale::make(std::numeric_limits<double>::max());
    REQUIRE(nonsense.has_value());
    CHECK(view::center_for(station, beside_details(), camera, *nonsense) ==
          station);
  }
}

TEST_CASE("the least pan that brings a station into the free map",
          "[view][camera][flight]") {
  const double zoom = 7;
  const core::Location middle = at(30, -88);
  const view::CameraView camera = looking_at(middle, zoom, 960, 600);
  // The station `x`, `y` px from the map's top left.
  const auto station_at = [&camera](double x, double y) {
    return core::from_mercator(
        known(view::mercator_at(camera, {.x = x, .y = y})));
  };
  // Where the station at (x, y) shows after the pan.
  const auto after = [&](double x, double y,
                         const std::optional<view::ScreenRect>& free) {
    const core::Location station = station_at(x, y);
    const core::Location center =
        view::nearest_center_for(station, free, camera);
    return place_of(station, center, zoom, 960, 600);
  };
  const auto check_at = [](view::ScreenPoint place, double x, double y) {
    CHECK_THAT(place.x, WithinAbs(x, 1e-6));
    CHECK_THAT(place.y, WithinAbs(y, 1e-6));
  };

  // In the free map: it stays, as does everything when nothing is free.
  check_at(after(200, 300, beside_details()), 200, 300);
  check_at(after(700, 300, std::nullopt), 700, 300);
  // Under the card: west only, to the free map's edge.
  check_at(after(700, 300, beside_details()), 370, 300);
  // Past a corner: both ways.
  check_at(after(700, 590, beside_details()), 370, 568);
  check_at(after(10, 20, beside_details()), 80, 66);
}

TEST_CASE("the least pan across the antimeridian and at a pole",
          "[view][camera][flight]") {
  // The map stands just west of the antimeridian; the station is east of
  // it, under the card: 0.5 degrees are 91 px at this zoom.
  const view::CameraView camera = looking_at(at(-16.8, 179.8), 7, 960, 600);
  const core::Location station = at(-16.8, -179.7);
  const core::Location center =
      view::nearest_center_for(station, beside_details(), camera);
  CHECK(center.lon() < -179.0);
  CHECK_THAT(place_of(station, center, 7, 960, 600).x, WithinAbs(370, 1e-6));

  // At the world's north edge a pan further north is not to be had: the
  // station stays above the free map.
  const double half_view = 300.0 / (512.0 * 8.0);
  const auto edge = core::MercatorPoint::make({.x = 0.5, .y = half_view});
  REQUIRE(edge.has_value());
  const view::CameraView north =
      looking_at(core::from_mercator(*edge), 3, 960, 600);
  const core::Location pole = at(90, 0);
  const core::Location held =
      view::nearest_center_for(pole, beside_details(), north);
  CHECK_THAT(core::to_mercator(held).y(), WithinAbs(half_view, 1e-9));
  CHECK_THAT(place_of(pole, held, 3, 960, 600).x, WithinAbs(370, 1e-6));
}
