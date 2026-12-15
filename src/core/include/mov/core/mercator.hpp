// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <compare>
#include <cstdint>
#include <expected>

#include "mov/core/detail/numeric.hpp"
#include "mov/core/geo.hpp"

// Normalized Web Mercator (EPSG:3857 scaled to one world width), the plane
// the map draws in and PointIndex searches (docs/gui-design.md section 5.3).
// x runs east from the antimeridian, y south from the latitude limit, as in
// MapLibre's tile coordinates; one unit is one world width at every latitude.

namespace mov::core {

/// The latitude Web Mercator stops at, in degrees: atan(sinh(pi)), where the
/// projected world is square. to_mercator clamps to it.
inline constexpr double mercator_latitude_limit = 85.051128779806592;

/// Raw normalized coordinates, for MercatorPoint::make({.x = ..., .y = ...}).
// No default member initializers, as in LatLon: a designator left out is a
// -Werror compile error.
struct MercatorXy {
  double x;
  double y;
  friend constexpr bool operator==(const MercatorXy&,
                                   const MercatorXy&) = default;
};

enum class MercatorError : std::uint8_t {
  not_finite,
  x_out_of_range,
  y_out_of_range,
};

/// A point on the normalized Web Mercator plane: x in [0, 1) (0 is the
/// antimeridian, 0.5 Greenwich), y in [0, 1] (0 is the northern latitude
/// limit). The x range is half-open because x = 1 is x = 0 again.
class MercatorPoint {
 public:
  [[nodiscard]] static constexpr std::expected<MercatorPoint, MercatorError>
  make(MercatorXy p) noexcept {
    if (not detail::is_finite(p.x) or not detail::is_finite(p.y)) {
      return std::unexpected{MercatorError::not_finite};
    }
    if (p.x < 0.0 or p.x >= 1.0) {
      return std::unexpected{MercatorError::x_out_of_range};
    }
    if (p.y < 0.0 or p.y > 1.0) {
      return std::unexpected{MercatorError::y_out_of_range};
    }
    return MercatorPoint{p};
  }

  [[nodiscard]] constexpr double x() const noexcept { return xy_.x; }
  [[nodiscard]] constexpr double y() const noexcept { return xy_.y; }

  friend constexpr bool operator==(const MercatorPoint&,
                                   const MercatorPoint&) = default;

 private:
  explicit constexpr MercatorPoint(MercatorXy p) noexcept : xy_{p} {}

  MercatorXy xy_;
};

enum class MercatorDistanceError : std::uint8_t { not_finite, negative };

/// A distance on the Mercator plane, in world widths (a screen distance of
/// `px` pixels at style zoom `z` is px / (512 * 2^z)). Not a ground
/// distance: core::distance (great_circle.hpp) is that.
class MercatorDistance {
 public:
  [[nodiscard]] static constexpr std::expected<MercatorDistance,
                                               MercatorDistanceError>
  make(double world_widths) noexcept {
    if (not detail::is_finite(world_widths)) {
      return std::unexpected{MercatorDistanceError::not_finite};
    }
    if (world_widths < 0.0) {
      return std::unexpected{MercatorDistanceError::negative};
    }
    return MercatorDistance{world_widths};
  }

  [[nodiscard]] constexpr double world_widths() const noexcept {
    return value_;
  }

  friend constexpr std::partial_ordering operator<=>(
      const MercatorDistance&, const MercatorDistance&) = default;
  friend constexpr bool operator==(const MercatorDistance&,
                                   const MercatorDistance&) = default;

 private:
  explicit constexpr MercatorDistance(double v) noexcept : value_{v} {}

  double value_;
};

namespace detail {

/// |a - b| across the antimeridian: the shorter way round, in [0, 0.5].
[[nodiscard]] constexpr double wrapped_dx(double a, double b) noexcept {
  const double d = a < b ? b - a : a - b;
  return d <= 0.5 ? d : 1.0 - d;
}

/// The squared Mercator distance between (ax, ay) and (bx, by), the shorter
/// way round in x.
[[nodiscard]] constexpr double squared_mercator_distance(double ax, double ay,
                                                         double bx,
                                                         double by) noexcept {
  const double dx = wrapped_dx(ax, bx);
  const double dy = ay - by;
  return (dx * dx) + (dy * dy);
}

}  // namespace detail

/// The distance between two points on the Mercator plane, the shorter way
/// round: points either side of the antimeridian are close, as on the map.
[[nodiscard]] constexpr MercatorDistance distance_in_mercator(
    MercatorPoint a, MercatorPoint b) noexcept {
  return *MercatorDistance::make(detail::square_root(
      detail::squared_mercator_distance(a.x(), a.y(), b.x(), b.y())));
}

enum class MercatorBoxError : std::uint8_t { north_below_south };

/// A rectangle on the Mercator plane, closed on every side. When its west
/// edge is east of its east edge (west() > east()) it crosses the
/// antimeridian and holds [west, 1) and [0, east]. A view wider than the
/// world is the box from x = 0 to the largest x below 1.
class MercatorBox {
 public:
  [[nodiscard]] static constexpr std::expected<MercatorBox, MercatorBoxError>
  make(MercatorPoint north_west, MercatorPoint south_east) noexcept {
    if (north_west.y() > south_east.y()) {
      return std::unexpected{MercatorBoxError::north_below_south};
    }
    return MercatorBox{north_west, south_east};
  }

  [[nodiscard]] constexpr double west() const noexcept { return nw_.x(); }
  [[nodiscard]] constexpr double east() const noexcept { return se_.x(); }
  [[nodiscard]] constexpr double north() const noexcept { return nw_.y(); }
  [[nodiscard]] constexpr double south() const noexcept { return se_.y(); }

  [[nodiscard]] constexpr bool crosses_antimeridian() const noexcept {
    return west() > east();
  }

  [[nodiscard]] constexpr bool contains(MercatorPoint p) const noexcept {
    return contains_x(p.x()) and p.y() >= north() and p.y() <= south();
  }

  friend constexpr bool operator==(const MercatorBox&,
                                   const MercatorBox&) = default;

 private:
  constexpr MercatorBox(MercatorPoint nw, MercatorPoint se) noexcept
      : nw_{nw}, se_{se} {}

  [[nodiscard]] constexpr bool contains_x(double x) const noexcept {
    if (crosses_antimeridian()) {
      return x >= west() or x <= east();
    }
    return x >= west() and x <= east();
  }

  MercatorPoint nw_;
  MercatorPoint se_;
};

/// The Web Mercator position of `p`. Latitude is clamped to
/// +-mercator_latitude_limit, so the poles land on the top and bottom edges;
/// longitude 180 is x = 0, the same meridian as -180.
[[nodiscard]] MercatorPoint to_mercator(Location p) noexcept;

/// The Location of a Mercator point: the inverse of to_mercator for
/// latitudes within the limit (y = 0 and 1 give +-mercator_latitude_limit).
[[nodiscard]] Location from_mercator(MercatorPoint p) noexcept;

}  // namespace mov::core
