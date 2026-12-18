// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// MapCamera (docs/gui-design.md §5.4): the view it derives from the map's
// corners, the boxes it ignores, and settled() 150 ms after the last change,
// on a ManualTime.

#include <QObject>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <limits>
#include <utility>

#include "mov/app/geo_point.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/view_box.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/time.hpp"
#include "mov/test/manual_time.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::GeoPoint;
using mov::app::MapCamera;
using mov::app::ViewBox;

constexpr mov::core::Time start{std::chrono::sys_days{
    std::chrono::year{2026} / std::chrono::December / 15}};

/// The Gulf coast, 1600 x 1000 px.
ViewBox gulf() {
  return {.north_west = GeoPoint{.lat = 34, .lon = -98},
          .south_east = GeoPoint{.lat = 24, .lon = -78},
          .width_px = 1600,
          .height_px = 1000};
}

bool contains(const MapCamera& camera, double lat, double lon) {
  const auto& view = camera.current();
  const auto at = mov::core::Location::make({.lat = lat, .lon = lon});
  return view.has_value() and at.has_value() and
         view->box.contains(mov::core::to_mercator(*at));
}

}  // namespace

TEST_CASE("the camera keeps the view the map reports", "[app][camera]") {
  mov::test::ManualTime time{start};
  MapCamera camera{time};
  int settled = 0;
  QObject::connect(&camera, &MapCamera::settled, &camera, [&] { ++settled; });
  CHECK(not camera.current());
  CHECK(not camera.settled_view());

  camera.setView(gulf());
  REQUIRE(camera.current());
  CHECK(contains(camera, 30.4, -87.2));      // Pensacola
  CHECK(not contains(camera, 40.6, -74.0));  // New York
  // About zoom 5.3: 1600 px over 20 degrees.
  const auto& view = camera.current();
  CHECK((view.has_value() and
         std::abs(view->scale.zoom().value() -
                  std::log2(1600.0 / (512.0 * 20.0 / 360.0))) < 1e-9));
  CHECK(not camera.settled_view());
  CHECK(time.active_timers() == 1);

  // Settled 150 ms after the last change, not before.
  time.advance(149ms);
  CHECK(settled == 0);
  time.advance(1ms);
  CHECK(settled == 1);
  CHECK(camera.settled_view() == camera.current());
}

TEST_CASE("each change restarts the settle; the same view does not",
          "[app][camera]") {
  mov::test::ManualTime time{start};
  MapCamera camera{time};
  int settled = 0;
  QObject::connect(&camera, &MapCamera::settled, &camera, [&] { ++settled; });
  ViewBox box = gulf();
  camera.setView(box);
  time.advance(100ms);
  box.north_west.lon = -97;  // panned
  camera.setView(box);
  time.advance(100ms);
  CHECK(settled == 0);
  const auto panned = camera.current();
  // The same view again: no restart, so it settles 150 ms after the pan.
  camera.setView(box);
  time.advance(50ms);
  CHECK(settled == 1);
  CHECK(camera.settled_view() == panned);
  // Nothing more to settle.
  time.advance(1s);
  CHECK(settled == 1);
}

TEST_CASE("a box that makes no view is ignored", "[app][camera]") {
  mov::test::ManualTime time{start};
  MapCamera camera{time};
  camera.setView(gulf());
  const auto before = camera.current();
  REQUIRE(before);
  const double nan = std::numeric_limits<double>::quiet_NaN();

  ViewBox off_map = gulf();
  off_map.north_west = GeoPoint{.lat = nan, .lon = nan};  // toCoordinate off it
  camera.setView(off_map);
  ViewBox no_size = gulf();
  no_size.width_px = 0;
  camera.setView(no_size);
  ViewBox negative = gulf();
  negative.height_px = -1;
  camera.setView(negative);
  ViewBox reversed = gulf();
  std::swap(reversed.north_west, reversed.south_east);
  camera.setView(reversed);
  ViewBox out_of_range = gulf();
  out_of_range.south_east.lat = -91;
  camera.setView(out_of_range);

  CHECK(camera.current() == before);
  time.advance(MapCamera::settle_delay);
  CHECK(camera.settled_view() == before);
}
