// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/mercator.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "mov/core/detail/numeric.hpp"
#include "mov/core/geo.hpp"

namespace mov::core {

MercatorPoint to_mercator(Location p) noexcept {
  // Location keeps lon in (-180, 180], so x is in (0, 1]; 180 wraps to 0.
  const double unwrapped = (p.lon() + 180.0) / 360.0;
  const double x = unwrapped >= 1.0 ? unwrapped - 1.0 : unwrapped;
  // At and beyond the limit the edges are exact, whatever the last bit of
  // asinh(tan(limit)) is.
  if (p.lat() >= mercator_latitude_limit) {
    return *MercatorPoint::make({.x = x, .y = 0.0});
  }
  if (p.lat() <= -mercator_latitude_limit) {
    return *MercatorPoint::make({.x = x, .y = 1.0});
  }
  const double phi = p.lat() * detail::radians_per_degree;
  // y = (1 - ln(tan(pi/4 + phi/2)) / pi) / 2, with ln(tan(...)) written as
  // asinh(tan(phi)), which keeps its precision near the equator. The clamp
  // absorbs a last-bit overshoot just inside the limit.
  const double y = std::clamp(
      0.5 - (std::asinh(std::tan(phi)) / (2.0 * std::numbers::pi)), 0.0, 1.0);
  return *MercatorPoint::make({.x = x, .y = y});
}

Location from_mercator(MercatorPoint p) noexcept {
  const double lat =
      std::atan(std::sinh(std::numbers::pi * (1.0 - (2.0 * p.y())))) /
      detail::radians_per_degree;
  // x in [0, 1) gives lon in [-180, 180); Location turns -180 into 180.
  const double lon = (p.x() * 360.0) - 180.0;
  return *Location::make({.lat = lat, .lon = lon});
}

}  // namespace mov::core
