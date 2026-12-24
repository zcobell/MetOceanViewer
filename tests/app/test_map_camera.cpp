// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// MapCamera (docs/gui-design.md §5.4): the view it derives from the map's
// corners, the boxes it ignores, and settled() 150 ms after the last change,
// on a ManualTime; the position it remembers in the settings (§4.10
// `state/camera`) when the view settles, where the map opens, and the home
// view of Reset (§5.6); the center a flight or the least pan to a station
// takes (docs/chart-design.md §7.1).

#include <QObject>
#include <QRectF>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <limits>
#include <utility>

#include "mov/app/geo_point.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/view_box.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/time.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/view/camera_position.hpp"
#include "mov/view/settings.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::GeoPoint;
using mov::app::MapCamera;
using mov::app::SettingsStore;
using mov::app::ViewBox;
using mov::view::CameraPosition;
using mov::view::UserSettings;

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
  SettingsStore settings{UserSettings{}};
  MapCamera camera{time, settings};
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
  SettingsStore settings{UserSettings{}};
  MapCamera camera{time, settings};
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
  SettingsStore settings{UserSettings{}};
  MapCamera camera{time, settings};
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

TEST_CASE("the map opens where the settings say, and resets home",
          "[app][camera]") {
  mov::test::ManualTime time{start};
  const auto pensacola =
      CameraPosition::make({.lat = 30.4044, .lon = -87.2112}, 9.25);
  REQUIRE(pensacola);
  SettingsStore settings{
      UserSettings{.preferences = {}, .remembered = {.camera = *pensacola}}};
  const MapCamera camera{time, settings};
  CHECK(camera.startCenter() == GeoPoint{.lat = 30.4044, .lon = -87.2112});
  CHECK(camera.startZoomLevel() == 9.25);
  CHECK(camera.homeCenter() == GeoPoint{.lat = 34.0, .lon = -83.5});
  CHECK(camera.homeZoomLevel() == 5.1);

  // On a first run, both are the home view.
  SettingsStore first{UserSettings{}};
  const MapCamera fresh{time, first};
  CHECK(fresh.startCenter() == fresh.homeCenter());
  CHECK(fresh.startZoomLevel() == fresh.homeZoomLevel());
}

TEST_CASE("a map made again opens where the last one was", "[app][camera]") {
  // A switch to or from Mapbox makes the map again (docs/gui-design.md
  // §5.1): it opens at the last position the old map reported, settled or
  // not.
  mov::test::ManualTime time{start};
  const auto pensacola =
      CameraPosition::make({.lat = 30.4044, .lon = -87.2112}, 9.25);
  REQUIRE(pensacola);
  SettingsStore settings{
      UserSettings{.preferences = {}, .remembered = {.camera = *pensacola}}};
  MapCamera camera{time, settings};
  CHECK(camera.openingCenter() == camera.startCenter());
  CHECK(camera.openingZoomLevel() == camera.startZoomLevel());

  camera.setPosition({.lat = 29.0, .lon = -88.0}, 5.3);
  CHECK(camera.openingCenter() == GeoPoint{.lat = 29.0, .lon = -88.0});
  CHECK(camera.openingZoomLevel() == 5.3);
  // Not a position: ignored, as setPosition ignores it.
  camera.setPosition({.lat = 95.0, .lon = -88.0}, 5.3);
  CHECK(camera.openingCenter() == GeoPoint{.lat = 29.0, .lon = -88.0});
  // The start is the session's first: unchanged.
  CHECK(camera.startCenter() == GeoPoint{.lat = 30.4044, .lon = -87.2112});
}

TEST_CASE("the camera's position is remembered when the view settles",
          "[app][camera]") {
  mov::test::ManualTime time{start};
  SettingsStore settings{UserSettings{}};
  MapCamera camera{time, settings};
  int changes = 0;
  QObject::connect(&settings, &SettingsStore::changed, &settings,
                   [&] { ++changes; });
  const auto stored = [&settings] {
    return settings.current().remembered.camera;
  };

  camera.setPosition({.lat = 29.0, .lon = -88.0}, 5.3);
  camera.setView(gulf());
  // Not while the map moves.
  time.advance(MapCamera::settle_delay - 1ms);
  CHECK(stored() == mov::view::home_camera());
  CHECK(changes == 0);
  time.advance(1ms);
  const auto expected = CameraPosition::make({.lat = 29.0, .lon = -88.0}, 5.3);
  REQUIRE(expected);
  CHECK(stored() == *expected);
  CHECK(changes == 1);

  SECTION("a position that is none is ignored; the last one stays") {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    camera.setPosition({.lat = nan, .lon = -88.0}, 5.3);
    camera.setPosition({.lat = 29.0, .lon = -88.0}, -2.0);
    ViewBox panned = gulf();
    panned.north_west.lon = -97;
    camera.setView(panned);
    time.advance(MapCamera::settle_delay);
    CHECK(stored() == *expected);
    CHECK(changes == 1);  // the same settings: no change
  }

  SECTION("the map's reading of the same place changes nothing") {
    camera.setPosition({.lat = 28.99999999, .lon = -88.00000001}, 5.30000001);
    ViewBox panned = gulf();
    panned.north_west.lon = -97.000001;
    camera.setView(panned);
    time.advance(MapCamera::settle_delay);
    CHECK(changes == 1);
  }
}

TEST_CASE("a new position alone restarts the settle", "[app][camera]") {
  mov::test::ManualTime time{start};
  SettingsStore settings{UserSettings{}};
  MapCamera camera{time, settings};
  int settled = 0;
  QObject::connect(&camera, &MapCamera::settled, &camera, [&] { ++settled; });

  // No setView: the position is remembered all the same.
  camera.setPosition({.lat = 29.0, .lon = -88.0}, 5.3);
  time.advance(MapCamera::settle_delay - 1ms);
  camera.setPosition({.lat = 29.5, .lon = -88.0}, 5.3);
  time.advance(MapCamera::settle_delay - 1ms);
  CHECK(settled == 0);
  // The same position again: no restart.
  camera.setPosition({.lat = 29.5, .lon = -88.0}, 5.3);
  time.advance(1ms);
  CHECK(settled == 1);
  const auto expected = CameraPosition::make({.lat = 29.5, .lon = -88.0}, 5.3);
  REQUIRE(expected);
  CHECK(settings.current().remembered.camera == *expected);
}

TEST_CASE("a position not yet settled is remembered when the camera goes",
          "[app][camera]") {
  mov::test::ManualTime time{start};
  SettingsStore settings{UserSettings{}};
  {
    MapCamera camera{time, settings};
    camera.setPosition({.lat = 29.0, .lon = -88.0}, 5.3);
    time.advance(MapCamera::settle_delay - 1ms);
    CHECK(settings.current().remembered.camera == mov::view::home_camera());
  }
  const auto expected = CameraPosition::make({.lat = 29.0, .lon = -88.0}, 5.3);
  REQUIRE(expected);
  CHECK(settings.current().remembered.camera == *expected);
}

// view::center_for and nearest_center_for have the numbers
// (test_camera_view.cpp); here, what QML hands over and gets back.
TEST_CASE("the camera's centers for a station", "[app][camera]") {
  mov::test::ManualTime time{start};
  SettingsStore settings{UserSettings{}};
  MapCamera camera{time, settings};
  const GeoPoint pensacola{.lat = 30.404, .lon = -87.211};
  // Beside a card: the left half of the map.
  const QRectF left_half{0, 0, 800, 1000};

  SECTION("before the first view: the station itself, and no pan") {
    CHECK(camera.centerFor(pensacola, left_half, 2) == pensacola);
    CHECK(camera.nearestCenterFor(pensacola, left_half) ==
          camera.openingCenter());
    return;
  }
  camera.setView(gulf());
  REQUIRE(camera.current());
  const auto check_lon = [](const GeoPoint& center, double lon) {
    INFO("lon " << center.lon);
    CHECK(std::abs(center.lon - lon) < 1e-9);
  };

  SECTION("a flight shows it in the free part's middle") {
    // 1600 px are 20 degrees: the free half's middle is 400 px, 5 degrees,
    // west of the map's; two levels in, a quarter of that.
    check_lon(camera.centerFor(pensacola, left_half, 0), pensacola.lon + 5);
    check_lon(camera.centerFor(pensacola, left_half, 2), pensacola.lon + 1.25);
  }
  SECTION("a flight with nothing free: in the map's middle") {
    check_lon(camera.centerFor(pensacola, QRectF{}, 0), pensacola.lon);
  }
  SECTION("the least pan brings it to the free part's edge") {
    // It stands 0.789 degrees east of the map's middle, that edge.
    check_lon(camera.nearestCenterFor(pensacola, left_half), -88 + 0.789);
  }
  SECTION("no pan for one in the free part, nor with nothing free") {
    const GeoPoint galveston{.lat = 29.3, .lon = -94.8};
    check_lon(camera.nearestCenterFor(galveston, left_half), -88);
    check_lon(camera.nearestCenterFor(pensacola, QRectF{}), -88);
  }
  SECTION("no position, or a zoom no map has") {
    const GeoPoint nowhere{.lat = 95, .lon = 0};
    CHECK(camera.centerFor(nowhere, left_half, 0) == nowhere);
    CHECK(camera.nearestCenterFor(nowhere, left_half) ==
          camera.openingCenter());
    CHECK(camera.centerFor(pensacola, left_half, 1e6) == pensacola);
  }
}
