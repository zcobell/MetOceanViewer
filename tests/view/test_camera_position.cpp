// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// CameraPosition (mov/view/camera_position.hpp; docs/gui-design.md §4.10,
// §5.6): what make() takes and refuses, its rounding, and the home view.

#include <catch2/catch_test_macros.hpp>
#include <limits>

#include "mov/view/camera_position.hpp"

namespace {

using mov::view::CameraPosition;
using mov::view::CameraPositionError;

CameraPosition position(double lat, double lon, double zoom) {
  const auto made = CameraPosition::make({.lat = lat, .lon = lon}, zoom);
  REQUIRE(made.has_value());
  return *made;
}

}  // namespace

TEST_CASE("the home view is the Gulf and Atlantic coasts",
          "[view][camera_position]") {
  const CameraPosition home = mov::view::home_camera();
  CHECK(home.center().lat() == 34.0);
  CHECK(home.center().lon() == -83.5);
  CHECK(home.zoom_level() == 5.1);
}

TEST_CASE("a camera position keeps what the map reports, rounded",
          "[view][camera_position]") {
  const CameraPosition gulf = position(30.4044, -87.2112, 9.25);
  CHECK(gulf.center().lat() == 30.4044);
  CHECK(gulf.center().lon() == -87.2112);
  CHECK(gulf.zoom_level() == 9.25);

  // The map's reading of a center it was given is that center.
  CHECK(position(33.99999999, -83.50000001, 5.10000002) ==
        mov::view::home_camera());
  // To 1e-6 degree and 1e-4 zoom level.
  CHECK(position(30.1234564, -87.9876546, 7.12344).center().lat() == 30.123456);
  CHECK(position(30.1234564, -87.9876546, 7.12344).center().lon() ==
        -87.987655);
  CHECK(position(30.1234564, -87.9876546, 7.12344).zoom_level() == 7.1234);
  // Rounding again changes nothing.
  const CameraPosition once = position(12.3456789, 98.7654321, 3.33333);
  CHECK(position(once.center().lat(), once.center().lon(), once.zoom_level()) ==
        once);
}

TEST_CASE("a camera position's longitude is normalized",
          "[view][camera_position]") {
  CHECK(position(10, 200, 3).center().lon() == -160.0);
  CHECK(position(10, -180, 3).center().lon() == 180.0);
  // Rounded to -180, then normalized.
  CHECK(position(10, -179.9999999, 3).center().lon() == 180.0);
  CHECK(position(-0.0000001, 0, 0).center().lat() == 0.0);
}

TEST_CASE("a camera position refuses what no map shows",
          "[view][camera_position]") {
  const auto error = [](double lat, double lon, double zoom) {
    const auto made = CameraPosition::make({.lat = lat, .lon = lon}, zoom);
    REQUIRE_FALSE(made.has_value());
    return made.error();
  };
  constexpr double nan = std::numeric_limits<double>::quiet_NaN();
  constexpr double inf = std::numeric_limits<double>::infinity();
  CHECK(error(nan, 0, 5) == CameraPositionError::not_finite);
  CHECK(error(0, inf, 5) == CameraPositionError::not_finite);
  CHECK(error(0, 0, nan) == CameraPositionError::not_finite);
  CHECK(error(0, 0, -inf) == CameraPositionError::not_finite);
  CHECK(error(90.5, 0, 5) == CameraPositionError::out_of_range);
  CHECK(error(0, -181, 5) == CameraPositionError::out_of_range);
  CHECK(error(0, 361, 5) == CameraPositionError::out_of_range);
  CHECK(error(0, 0, -0.5) == CameraPositionError::out_of_range);
  CHECK(error(0, 0, CameraPosition::max_zoom_level + 0.1) ==
        CameraPositionError::out_of_range);
  // The bounds themselves.
  CHECK(position(-90, 0, 0).zoom_level() == 0.0);
  CHECK(position(90, 360, CameraPosition::max_zoom_level).center().lon() ==
        0.0);
}
