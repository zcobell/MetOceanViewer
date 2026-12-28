// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <cstdint>
#include <expected>
#include <numeric>
#include <optional>

#include "mov/core/finite.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/view/view_scale.hpp"

/// What the map shows, from what QML reports of it (docs/gui-design.md
/// section 5.4): the view on the Mercator plane, the box the in-view counts
/// search, and the scale picking converts pixels with; and the center a
/// flight or a pan gives the map (docs/chart-design.md section 7.1).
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

/// Raw edges, for ScreenRect::make({.left = ..., .top = ..., .right = ...,
/// .bottom = ...}).
struct ScreenEdges {
  double left;
  double top;
  double right;
  double bottom;
  friend constexpr bool operator==(const ScreenEdges&,
                                   const ScreenEdges&) = default;
};

enum class ScreenRectError : std::uint8_t { not_finite, empty };

/// A rectangle of the map in ScreenPoint's pixels, finite and never empty:
/// the part no card covers (docs/chart-design.md section 7.1).
class ScreenRect {
 public:
  [[nodiscard]] static constexpr std::expected<ScreenRect, ScreenRectError>
  make(ScreenEdges e) noexcept {
    if (not core::is_finite(e.left) or not core::is_finite(e.top) or
        not core::is_finite(e.right) or not core::is_finite(e.bottom)) {
      return std::unexpected{ScreenRectError::not_finite};
    }
    if (e.left >= e.right or e.top >= e.bottom) {
      return std::unexpected{ScreenRectError::empty};
    }
    return ScreenRect{e};
  }

  [[nodiscard]] constexpr ScreenPoint middle() const noexcept {
    return {.x = std::midpoint(e_.left, e_.right),
            .y = std::midpoint(e_.top, e_.bottom)};
  }

  [[nodiscard]] constexpr const ScreenEdges& edges() const noexcept {
    return e_;
  }

  /// The point of the rectangle nearest to `point`: `point` itself when it
  /// is inside.
  [[nodiscard]] constexpr ScreenPoint nearest_to(
      ScreenPoint point) const noexcept {
    return {.x = std::clamp(point.x, e_.left, e_.right),
            .y = std::clamp(point.y, e_.top, e_.bottom)};
  }

  friend constexpr bool operator==(const ScreenRect&,
                                   const ScreenRect&) = default;

 private:
  explicit constexpr ScreenRect(ScreenEdges e) noexcept : e_{e} {}

  ScreenEdges e_;
};

/// The map's center for a flight to `station`: the one that shows it in the
/// middle of `free`, the part of the map no card covers, on `camera`'s map
/// at the scale `scale` (the flight's zoom); in the middle of the map when
/// nothing is free (nullopt).
///
/// The map never shows past the world's north or south edge, so near a pole
/// the center stops where the view meets the edge, and the station shows as
/// near to that middle as it can. The longitude is wrapped, as the map's is.
/// `station` for a scale that shows the world smaller than a pixel, whose
/// pixels overflow the plane.
[[nodiscard]] core::Location center_for(core::Location station,
                                        const std::optional<ScreenRect>& free,
                                        const CameraView& camera,
                                        ViewScale scale) noexcept;

/// The map's center, at `camera`'s zoom, that brings `station` into `free`
/// by the shortest pan: `camera`'s own center when it is there already, or
/// when nothing is free. The station's place now is its copy nearest the
/// middle of the map (a view over one world wide shows several). Held at
/// the poles as center_for is.
[[nodiscard]] core::Location nearest_center_for(
    core::Location station, const std::optional<ScreenRect>& free,
    const CameraView& camera) noexcept;

}  // namespace mov::view
