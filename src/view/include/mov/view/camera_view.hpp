// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>
#include <expected>
#include <optional>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/view/view_scale.hpp"

/// What the map shows, from what QML reports of it (docs/gui-design.md
/// section 5.4): the view on the Mercator plane, the box the in-view counts
/// search, and the scale picking converts pixels with.
namespace mov::view {

/// The map's corners as the map reports them (Map.toCoordinate of the top
/// left and bottom right pixels) and its size in pixels. Bearing and tilt
/// are 0 (section 5.6), so the corners are the north-west and south-east.
struct ViewCorners {
  core::Location north_west;
  core::Location south_east;
  Pixels width;
  Pixels height;
  friend constexpr bool operator==(const ViewCorners&,
                                   const ViewCorners&) = default;
};

enum class CameraViewError : std::uint8_t {
  empty,             ///< no pixels in one direction, or no Mercator width
  corners_reversed,  ///< the north-west corner is south of the south-east
};

/// A view of the map, derived once from its corners.
struct CameraView {
  /// Center and extent on the unwrapped Mercator plane.
  core::MercatorView view;
  /// MercatorBox::of_view(view): what the in-view counts search.
  core::MercatorBox box;
  /// ViewScale::of_view(view, width): what pick converts pixels with, and
  /// whence the style zoom (ViewScale::zoom).
  ViewScale scale;
  friend constexpr bool operator==(const CameraView&,
                                   const CameraView&) = default;
};

/// The view the corners show. Its height is the corners' Mercator height.
/// Its width is the corners' eastward span from west to east (across the
/// antimeridian when the east corner's x is the smaller), plus the whole
/// worlds that the span alone cannot tell: corners wrapped into
/// [-180, 180] give the same longitudes for a view one world wider, so the
/// count of extra worlds is the one that brings the width nearest what the
/// pixel aspect gives (height * width px / height px; Web Mercator pixels
/// are square). Qt Location keeps a view within one world, so it is 0 in
/// practice; a span of 0 with the aspect of a whole world is one world.
[[nodiscard]] std::expected<CameraView, CameraViewError> camera_view(
    const ViewCorners& corners) noexcept;

/// A point of the map in logical pixels from its top-left corner, as the
/// map's pointer handlers report it. Any value: a pointer may be off the
/// map.
struct ScreenPoint {
  double x;
  double y;
  friend constexpr bool operator==(const ScreenPoint&,
                                   const ScreenPoint&) = default;
};

/// Where `point` of `view` lies on the Mercator plane, for picking
/// (docs/gui-design.md section 5.3): x wrapped into [0, 1), as the map
/// repeats the world sideways. Pixels are square, so both axes use
/// view.scale. nullopt for a point that is not finite or lies beyond the
/// world's north or south edge (y outside [0, 1]), where nothing is drawn.
[[nodiscard]] std::optional<core::MercatorPoint> mercator_at(
    const CameraView& view, ScreenPoint point) noexcept;

}  // namespace mov::view
