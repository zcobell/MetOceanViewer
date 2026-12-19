// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// A map view for the pointer's tests (docs/gui-design.md §5.3, §5.4): the
// ViewBox the map would report for a view centred on a station at a style
// zoom, and where a station is in it, in pixels. For Qt tests that link
// app.

#include <QPointF>
#include <catch2/catch_test_macros.hpp>
#include <cmath>

#include "mov/app/geo_point.hpp"
#include "mov/app/view_box.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"

namespace mov::test {

/// The location at `lat`, `lon`, which must be one (it throws otherwise).
/// No REQUIRE: the tests' constants are made before Catch2 runs.
[[nodiscard]] inline core::Location location(double lat, double lon) {
  return core::Location::make({.lat = lat, .lon = lon}).value();
}

/// A view `width` × `height` px centred on `centre` at MapLibre's style
/// zoom `zoom` (the world 512 · 2^zoom px wide). Away from the poles and
/// the antimeridian.
struct MapView {
  core::Location centre;
  double zoom;
  double width;
  double height;

  [[nodiscard]] double world_widths_per_pixel() const {
    return 1.0 / (512.0 * std::exp2(zoom));
  }

  /// What the map reports of it: its corners and size.
  [[nodiscard]] ::mov::app::ViewBox box() const {
    const core::MercatorPoint c = core::to_mercator(centre);
    const double per_pixel = world_widths_per_pixel();
    const auto corner = [&](double dx_px, double dy_px) {
      const auto p = core::MercatorPoint::make(
          {.x = c.x() + (dx_px * per_pixel), .y = c.y() + (dy_px * per_pixel)});
      REQUIRE(p.has_value());
      const core::Location l = core::from_mercator(p.value_or(c));
      return ::mov::app::GeoPoint{.lat = l.lat(), .lon = l.lon()};
    };
    return {.north_west = corner(-width / 2.0, -height / 2.0),
            .south_east = corner(width / 2.0, height / 2.0),
            .width_px = width,
            .height_px = height};
  }

  /// Where `at` is in the view, in logical pixels from its top-left.
  [[nodiscard]] QPointF pixel_of(core::Location at) const {
    const core::MercatorPoint c = core::to_mercator(centre);
    const core::MercatorPoint p = core::to_mercator(at);
    const double per_pixel = world_widths_per_pixel();
    return {(width / 2.0) + ((p.x() - c.x()) / per_pixel),
            (height / 2.0) + ((p.y() - c.y()) / per_pixel)};
  }
};

}  // namespace mov::test
