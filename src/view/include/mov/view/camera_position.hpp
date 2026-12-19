// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>
#include <expected>

#include "mov/core/geo.hpp"

/// Where the map looks, as the map's own center and zoom level
/// (docs/gui-design.md §4.10 `state/camera`, §5.6): what the app remembers
/// across a restart and what the map's Reset returns to.
namespace mov::view {

enum class CameraPositionError : std::uint8_t {
  not_finite,    ///< a coordinate or the zoom level is NaN or infinite
  out_of_range,  ///< outside what CameraPosition::make allows
};

/// A center and a zoom level, as Qt Location's Map reports them
/// (`center`, `zoomLevel`: MapLibre's style zoom plus one).
///
/// make() rounds the center to 1e-6 degree (about 0.1 m) and the zoom level
/// to 1e-4, so the map's reading of a position it was given (34.0 can come
/// back as 33.99999999) is the same position, and the shortest decimal
/// text of each value reads back as the same value (the settings file
/// round-trips it exactly).
class CameraPosition {
 public:
  /// The largest zoom level accepted: beyond any map's (the MapLibre
  /// plugin's is 20.7). Only nonsense is refused; the map clamps the rest.
  static constexpr double max_zoom_level = 24.0;

  /// The position at `center` (a core::Location: latitude in [-90, 90],
  /// longitude in [-180, 360], normalized to (-180, 180]) and
  /// `zoom_level` in [0, max_zoom_level], both rounded.
  [[nodiscard]] static std::expected<CameraPosition, CameraPositionError> make(
      core::LatLon center, double zoom_level) noexcept;

  [[nodiscard]] const core::Location& center() const noexcept {
    return center_;
  }
  [[nodiscard]] double zoom_level() const noexcept { return zoom_level_; }

  friend bool operator==(const CameraPosition&,
                         const CameraPosition&) = default;

 private:
  CameraPosition(core::Location center, double zoom_level) noexcept
      : center_{center}, zoom_level_{zoom_level} {}

  core::Location center_;
  double zoom_level_;
};

/// The view the map opens on at the first start, and returns to on Reset:
/// the US Gulf and Atlantic coasts, (34.0, -83.5) at zoom level 5.1.
[[nodiscard]] CameraPosition home_camera() noexcept;

}  // namespace mov::view
