// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/great_circle.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

#include "mov/core/detail/numeric.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/units.hpp"
#include "vector_math.hpp"

namespace mov::core {

namespace {

using detail::radians_per_degree;

[[nodiscard]] bool at_pole(Location p) noexcept {
  return p.lat() == 90.0 or p.lat() == -90.0;
}

// Every great circle through a point passes through its antipode, so
// neither the same point nor the opposite one has a bearing; and at a pole
// every direction is south or every one north, so none is the bearing.
// Longitude is in (-180, 180], so antipodal longitudes differ by exactly
// 180.
[[nodiscard]] bool no_direction(Location from, Location to) noexcept {
  const double dlon =
      from.lon() < to.lon() ? to.lon() - from.lon() : from.lon() - to.lon();
  const bool same = from.lat() == to.lat() and dlon == 0.0;
  const bool antipode = from.lat() == -to.lat() and dlon == 180.0;
  return at_pole(from) or same or antipode;
}

}  // namespace

Length distance(Location a, Location b) noexcept {
  const double phi_a = a.lat() * radians_per_degree;
  const double phi_b = b.lat() * radians_per_degree;
  const double half_dphi = (phi_b - phi_a) / 2.0;
  // sin^2 has period pi, so a longitude difference across the antimeridian
  // (359 degrees for 179.5 and -179.5) gives the same result as the short
  // way round (1 degree).
  const double half_dlambda = (b.lon() - a.lon()) * radians_per_degree / 2.0;
  const double sin_half_dphi = std::sin(half_dphi);
  const double sin_half_dlambda = std::sin(half_dlambda);
  const double h =
      (sin_half_dphi * sin_half_dphi) +
      (std::cos(phi_a) * std::cos(phi_b) * sin_half_dlambda * sin_half_dlambda);
  // Rounding can push h a hair above 1 near the antipodes.
  const double central_angle = 2.0 * std::asin(std::sqrt(std::min(1.0, h)));
  return earth_mean_radius * central_angle;
}

std::optional<Bearing> initial_bearing(Location from, Location to) noexcept {
  if (no_direction(from, to)) {
    return std::nullopt;
  }
  const double phi_1 = from.lat() * radians_per_degree;
  const double phi_2 = to.lat() * radians_per_degree;
  const double dlambda = (to.lon() - from.lon()) * radians_per_degree;
  const double east = std::sin(dlambda) * std::cos(phi_2);
  const double north = (std::cos(phi_1) * std::sin(phi_2)) -
                       (std::sin(phi_1) * std::cos(phi_2) * std::cos(dlambda));
  return Bearing{
      detail::compass_degrees(std::atan2(east, north) / radians_per_degree)};
}

}  // namespace mov::core
