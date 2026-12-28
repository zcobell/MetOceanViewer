// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/nearest_on_ground.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

#include "mov/core/detail/numeric.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/great_circle.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/units.hpp"

namespace mov::core {

namespace {

constexpr MercatorEdges whole_width{
    .west = 0.0, .width = 1.0, .north = 0.0, .south = 1.0};

// The Mercator y of a latitude in degrees; past a pole it is the pole's.
double y_of(double lat) noexcept {
  const auto on_meridian =
      Location::make({.lat = std::clamp(lat, -90.0, 90.0), .lon = 0.0});
  return to_mercator(*on_meridian).y();
}

}  // namespace

std::optional<MercatorBox> ground_box(Location center, Length radius) noexcept {
  if (not(radius >= Length{})) {  // negative or NaN
    return std::nullopt;
  }
  // The circle's angular radius, seen from the center of the earth.
  const Length reach = (radius * 1.01) + Length::in(1.0, LengthUnit::meter);
  const double angle = std::min(reach / earth_mean_radius, std::numbers::pi);
  const double phi = center.lat() * detail::radians_per_degree;
  const double degrees = angle / detail::radians_per_degree;
  MercatorEdges edges = whole_width;
  edges.north = y_of(center.lat() + degrees);
  edges.south = y_of(center.lat() - degrees);
  // Short of the poles the circle's easternmost point is not at the center's
  // latitude: sin(dlon) = sin(angle) / cos(phi).
  if (std::abs(phi) + angle < std::numbers::pi / 2.0) {
    const double dlon =
        std::asin(std::min(1.0, std::sin(angle) / std::cos(phi)));
    const MercatorBox columns =
        *MercatorBox::of_view({.center_x = to_mercator(center).x(),
                               .center_y = 0.5,
                               .width = dlon / std::numbers::pi,
                               .height = 1.0});
    edges.west = columns.west();
    edges.width = columns.width();
  }
  return *MercatorBox::make(edges);
}

}  // namespace mov::core
