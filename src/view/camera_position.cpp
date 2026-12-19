// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/camera_position.hpp"

#include <cmath>
#include <expected>

#include "mov/core/finite.hpp"
#include "mov/core/geo.hpp"

namespace mov::view {

namespace {

constexpr double degree_steps = 1e6;  // 1e-6 degree
constexpr double zoom_steps = 1e4;    // 1e-4 zoom level

/// `value` to the nearest 1 / steps. Idempotent: the result is the double
/// nearest k / steps for an integer k, and k / steps * steps rounds to k.
[[nodiscard]] double rounded(double value, double steps) noexcept {
  return core::without_negative_zero(std::round(value * steps) / steps);
}

[[nodiscard]] CameraPositionError error_of(core::LocationError error) noexcept {
  return error == core::LocationError::not_finite
             ? CameraPositionError::not_finite
             : CameraPositionError::out_of_range;
}

}  // namespace

std::expected<CameraPosition, CameraPositionError> CameraPosition::make(
    core::LatLon center, double zoom_level) noexcept {
  if (not core::is_finite(zoom_level)) {
    return std::unexpected{CameraPositionError::not_finite};
  }
  if (zoom_level < 0.0 or zoom_level > max_zoom_level) {
    return std::unexpected{CameraPositionError::out_of_range};
  }
  // Validated and normalized first, then rounded and made again: rounding
  // keeps a longitude in [-180, 180] (where -180 becomes 180) and a
  // latitude in [-90, 90].
  const auto location = core::Location::make(center);
  if (not location) {
    return std::unexpected{error_of(location.error())};
  }
  return core::Location::make({.lat = rounded(location->lat(), degree_steps),
                               .lon = rounded(location->lon(), degree_steps)})
      .transform([zoom_level](core::Location kept) {
        return CameraPosition{kept, rounded(zoom_level, zoom_steps)};
      })
      .transform_error(error_of);
}

CameraPosition home_camera() noexcept {
  // A position make() takes (tests/view/test_camera_position.cpp).
  return *CameraPosition::make({.lat = 34.0, .lon = -83.5}, 5.1);
}

}  // namespace mov::view
