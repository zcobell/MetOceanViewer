// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/great_circle.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

#include "mov/core/geo.hpp"
#include "mov/core/units.hpp"

namespace mov::core {

namespace {

constexpr double degrees_to_radians = std::numbers::pi / 180.0;

[[nodiscard]] bool at_pole(Location p) noexcept {
  return p.lat() == 90.0 or p.lat() == -90.0;
}

// Every great circle through a point passes through its antipode, so
// neither the same point nor the opposite one has a bearing. Longitude is
// in (-180, 180], so antipodal longitudes differ by exactly 180.
[[nodiscard]] bool no_direction(Location from, Location to) noexcept {
  const double dlon =
      from.lon() < to.lon() ? to.lon() - from.lon() : from.lon() - to.lon();
  const bool same = from.lat() == to.lat() and (dlon == 0.0 or at_pole(from));
  const bool antipode =
      from.lat() == -to.lat() and (dlon == 180.0 or at_pole(from));
  return same or antipode;
}

}  // namespace

Length distance(Location a, Location b) noexcept {
  const double phi_a = a.lat() * degrees_to_radians;
  const double phi_b = b.lat() * degrees_to_radians;
  const double half_dphi = (phi_b - phi_a) / 2.0;
  // sin^2 has period pi, so a longitude difference across the antimeridian
  // (359 degrees for 179.5 and -179.5) gives the same result as the short
  // way round (1 degree).
  const double half_dlambda = (b.lon() - a.lon()) * degrees_to_radians / 2.0;
  const double h = (std::sin(half_dphi) * std::sin(half_dphi)) +
                   (std::cos(phi_a) * std::cos(phi_b) * std::sin(half_dlambda) *
                    std::sin(half_dlambda));
  // Rounding can push h a hair above 1 near the antipodes.
  const double central_angle = 2.0 * std::asin(std::sqrt(std::min(1.0, h)));
  return earth_mean_radius * central_angle;
}

std::optional<Bearing> initial_bearing(Location from, Location to) noexcept {
  if (no_direction(from, to)) {
    return std::nullopt;
  }
  const double phi_1 = from.lat() * degrees_to_radians;
  const double phi_2 = to.lat() * degrees_to_radians;
  const double dlambda = (to.lon() - from.lon()) * degrees_to_radians;
  const double east = std::sin(dlambda) * std::cos(phi_2);
  const double north = (std::cos(phi_1) * std::sin(phi_2)) -
                       (std::sin(phi_1) * std::cos(phi_2) * std::cos(dlambda));
  double degrees = std::atan2(east, north) / degrees_to_radians;  // (-180, 180]
  if (degrees < 0.0) {
    degrees += 360.0;
  }
  // -1e-15 + 360 rounds to 360, and -0 must read as 0.
  if (degrees >= 360.0 or degrees == 0.0) {
    degrees = 0.0;
  }
  return Bearing{degrees};
}

}  // namespace mov::core
