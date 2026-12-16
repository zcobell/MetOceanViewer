// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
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
    // -0.0 passes the range checks; store +0.0 so equal points have equal
    // bits.
    return MercatorPoint{MercatorXy{.x = detail::without_negative_zero(p.x),
                                    .y = detail::without_negative_zero(p.y)}};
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

/// A distance on the Mercator plane, in world widths. Not a ground distance:
/// core::distance (great_circle.hpp) is that.
class MercatorDistance {
 public:
  /// `world_widths` world widths: finite and not negative.
  [[nodiscard]] static constexpr std::expected<MercatorDistance,
                                               MercatorDistanceError>
  in_world_widths(double world_widths) noexcept {
    if (not detail::is_finite(world_widths)) {
      return std::unexpected{MercatorDistanceError::not_finite};
    }
    if (world_widths < 0.0) {
      return std::unexpected{MercatorDistanceError::negative};
    }
    return MercatorDistance{detail::without_negative_zero(world_widths)};
  }

  /// A screen distance of `pixels` in a view that shows
  /// `world_widths_per_pixel` world widths in each pixel (the view's
  /// Mercator width over its width in pixels). Taken from the view itself,
  /// not through a zoom level and 2^zoom, so nothing rounds on the way.
  [[nodiscard]] static constexpr std::expected<MercatorDistance,
                                               MercatorDistanceError>
  of_pixels(double pixels, double world_widths_per_pixel) noexcept {
    if (not detail::is_finite(pixels) or
        not detail::is_finite(world_widths_per_pixel)) {
      return std::unexpected{MercatorDistanceError::not_finite};
    }
    return in_world_widths(pixels * world_widths_per_pixel);
  }

  [[nodiscard]] constexpr double world_widths() const noexcept {
    return value_;
  }

  // Never NaN, so the order is total; weak rather than strong only because
  // a double is compared by value, not by representation.
  friend constexpr std::weak_ordering operator<=>(
      const MercatorDistance& a, const MercatorDistance& b) noexcept {
    if (a.value_ < b.value_) {
      return std::weak_ordering::less;
    }
    if (b.value_ < a.value_) {
      return std::weak_ordering::greater;
    }
    return std::weak_ordering::equivalent;
  }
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
  return *MercatorDistance::in_world_widths(detail::square_root(
      detail::squared_mercator_distance(a.x(), a.y(), b.x(), b.y())));
}

/// Raw box edges, for MercatorBox::make({.west = ..., .width = ...,
/// .north = ..., .south = ...}).
struct MercatorEdges {
  double west;
  double width;
  double north;
  double south;
  friend constexpr bool operator==(const MercatorEdges&,
                                   const MercatorEdges&) = default;
};

/// What a map view shows, on the unwrapped Mercator plane: its center and
/// its extent in world widths. center_x may be any finite value (a camera
/// panned round the world twice is at x + 2), and the view may reach past
/// the top or bottom of the world.
struct MercatorView {
  double center_x;
  double center_y;
  double width;
  double height;
  friend constexpr bool operator==(const MercatorView&,
                                   const MercatorView&) = default;
};

enum class MercatorBoxError : std::uint8_t {
  not_finite,
  west_out_of_range,
  width_out_of_range,
  y_out_of_range,
  north_below_south,
  negative_extent,
};

/// A rectangle on the Mercator plane, closed on every side: x from west()
/// eastward across width() world widths, y from north() to south(). A box
/// whose east edge, west() + width(), passes x = 1 crosses the antimeridian
/// and goes on from x = 0; width() = 1 is the whole world round.
class MercatorBox {
 public:
  /// west in [0, 1), width in [0, 1] (0 is a line), north and south in
  /// [0, 1] with north <= south.
  [[nodiscard]] static constexpr std::expected<MercatorBox, MercatorBoxError>
  make(MercatorEdges e) noexcept {
    if (not detail::is_finite(e.west) or not detail::is_finite(e.width) or
        not detail::is_finite(e.north) or not detail::is_finite(e.south)) {
      return std::unexpected{MercatorBoxError::not_finite};
    }
    if (e.west < 0.0 or e.west >= 1.0) {
      return std::unexpected{MercatorBoxError::west_out_of_range};
    }
    if (e.width < 0.0 or e.width > 1.0) {
      return std::unexpected{MercatorBoxError::width_out_of_range};
    }
    if (e.north < 0.0 or e.north > 1.0 or e.south < 0.0 or e.south > 1.0) {
      return std::unexpected{MercatorBoxError::y_out_of_range};
    }
    if (e.north > e.south) {
      return std::unexpected{MercatorBoxError::north_below_south};
    }
    return MercatorBox{
        MercatorEdges{.west = detail::without_negative_zero(e.west),
                      .width = detail::without_negative_zero(e.width),
                      .north = detail::without_negative_zero(e.north),
                      .south = detail::without_negative_zero(e.south)}};
  }

  /// The part of the world a view shows: its center plus and minus half its
  /// extent, wrapped once into [0, 1) in x and clamped to [0, 1] in y. A
  /// view at least one world wide is the whole world. Build it from the
  /// center and extent, never from the corners' wrapped longitudes: those
  /// cannot tell a view that crosses the antimeridian from one that does
  /// not, nor a view wider than the world from a narrow one.
  [[nodiscard]] static constexpr std::expected<MercatorBox, MercatorBoxError>
  of_view(MercatorView v) noexcept {
    if (not detail::is_finite(v.center_x) or
        not detail::is_finite(v.center_y) or not detail::is_finite(v.width) or
        not detail::is_finite(v.height)) {
      return std::unexpected{MercatorBoxError::not_finite};
    }
    if (v.width < 0.0 or v.height < 0.0) {
      return std::unexpected{MercatorBoxError::negative_extent};
    }
    const double north = std::clamp(v.center_y - (v.height / 2.0), 0.0, 1.0);
    const double south = std::clamp(v.center_y + (v.height / 2.0), 0.0, 1.0);
    if (v.width >= 1.0) {
      return make({.west = 0.0, .width = 1.0, .north = north, .south = south});
    }
    const double unwrapped_west = v.center_x - (v.width / 2.0);
    // x - floor(x) is in [0, 1] after rounding: -1e-17 gives 1 - 1e-17,
    // which rounds to 1.0, the antimeridian again.
    const double reduced = unwrapped_west - detail::floor_of(unwrapped_west);
    const double west = reduced >= 1.0 ? 0.0 : reduced;
    return make(
        {.west = west, .width = v.width, .north = north, .south = south});
  }

  [[nodiscard]] constexpr double west() const noexcept { return e_.west; }
  [[nodiscard]] constexpr double width() const noexcept { return e_.width; }
  [[nodiscard]] constexpr double north() const noexcept { return e_.north; }
  [[nodiscard]] constexpr double south() const noexcept { return e_.south; }

  /// The east edge on the unwrapped plane, west() + width(), in [0, 2): past
  /// 1 the box goes on from x = 0 to east() - 1.
  [[nodiscard]] constexpr double east() const noexcept {
    return e_.west + e_.width;
  }

  [[nodiscard]] constexpr bool spans_world() const noexcept {
    return e_.width >= 1.0;
  }

  [[nodiscard]] constexpr bool crosses_antimeridian() const noexcept {
    return east() > 1.0;
  }

  /// Whether the closed box holds `p`: x in [west, east], or x + 1 in it.
  [[nodiscard]] constexpr bool contains(MercatorPoint p) const noexcept {
    return contains_x(p.x()) and p.y() >= north() and p.y() <= south();
  }

  friend constexpr bool operator==(const MercatorBox&,
                                   const MercatorBox&) = default;

 private:
  explicit constexpr MercatorBox(MercatorEdges e) noexcept : e_{e} {}

  [[nodiscard]] constexpr bool contains_x(double x) const noexcept {
    // east() - 1 is exact for east() in [0.5, 2] (Sterbenz) and negative
    // below, so x <= east() - 1 is x + 1 <= east() without rounding. The
    // whole world is tested apart: west + 1 can round to 1.
    return spans_world() or (x >= west() and x <= east()) or x <= east() - 1.0;
  }

  MercatorEdges e_;
};

/// The Web Mercator position of `p`. Latitude is clamped to
/// +-mercator_latitude_limit, so the poles land on the top and bottom edges;
/// longitude 180 is x = 0, the same meridian as -180.
[[nodiscard]] MercatorPoint to_mercator(Location p) noexcept;

/// The Location of a Mercator point: the inverse of to_mercator for
/// latitudes within the limit (y = 0 and 1 give +-mercator_latitude_limit).
[[nodiscard]] Location from_mercator(MercatorPoint p) noexcept;

}  // namespace mov::core
