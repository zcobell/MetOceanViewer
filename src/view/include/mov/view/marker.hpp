// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <compare>
#include <cstdint>
#include <expected>
#include <limits>
#include <span>

#include "mov/core/mercator.hpp"

/// How big the map draws a station marker at each zoom, and the scale that
/// turns screen pixels into Mercator distances (docs/gui-design.md sections
/// 5.3 and 5.4). The map glue generates each style layer's radius
/// expression from the same table pick reads, so what is drawn and what is
/// picked cannot disagree.
namespace mov::view {

namespace detail {

/// Whether `v` is neither infinite nor NaN. Comparisons only: they are
/// constexpr on every toolchain, which std::isfinite is not, and a NaN
/// fails both.
[[nodiscard]] constexpr bool is_finite(double v) noexcept {
  constexpr double largest = std::numeric_limits<double>::max();
  return v >= -largest and v <= largest;
}

/// `v`, with -0 as +0, so equal values have equal bits.
[[nodiscard]] constexpr double without_negative_zero(double v) noexcept {
  return v == 0.0 ? 0.0 : v;
}

}  // namespace detail

enum class PixelsError : std::uint8_t { not_finite, negative };

/// A length on screen in logical (device-independent) pixels: finite and
/// not negative.
class Pixels {
 public:
  [[nodiscard]] static constexpr std::expected<Pixels, PixelsError> make(
      double pixels) noexcept {
    if (not detail::is_finite(pixels)) {
      return std::unexpected{PixelsError::not_finite};
    }
    if (pixels < 0.0) {
      return std::unexpected{PixelsError::negative};
    }
    return Pixels{detail::without_negative_zero(pixels)};
  }

  [[nodiscard]] constexpr double value() const noexcept { return value_; }

  // Never NaN, so the order is total (weak only because a double is
  // compared by value, not by representation).
  friend constexpr std::weak_ordering operator<=>(Pixels a, Pixels b) noexcept {
    if (a.value_ < b.value_) {
      return std::weak_ordering::less;
    }
    if (b.value_ < a.value_) {
      return std::weak_ordering::greater;
    }
    return std::weak_ordering::equivalent;
  }
  friend constexpr bool operator==(Pixels, Pixels) = default;

 private:
  explicit constexpr Pixels(double v) noexcept : value_{v} {}

  double value_;
};

enum class StyleZoomError : std::uint8_t { not_finite };

/// A MapLibre style zoom: the `["zoom"]` of a style expression, where zoom
/// z shows the world 512 * 2^z pixels wide. Any finite value; a view wider
/// than one world at its size has a negative zoom.
class StyleZoom {
 public:
  [[nodiscard]] static constexpr std::expected<StyleZoom, StyleZoomError> make(
      double zoom) noexcept {
    if (not detail::is_finite(zoom)) {
      return std::unexpected{StyleZoomError::not_finite};
    }
    return StyleZoom{detail::without_negative_zero(zoom)};
  }

  [[nodiscard]] constexpr double value() const noexcept { return value_; }

  friend constexpr std::weak_ordering operator<=>(StyleZoom a,
                                                  StyleZoom b) noexcept {
    if (a.value_ < b.value_) {
      return std::weak_ordering::less;
    }
    if (b.value_ < a.value_) {
      return std::weak_ordering::greater;
    }
    return std::weak_ordering::equivalent;
  }
  friend constexpr bool operator==(StyleZoom, StyleZoom) = default;

 private:
  explicit constexpr StyleZoom(double v) noexcept : value_{v} {}

  double value_;
};

/// The width of the world in pixels at style zoom 0: MapLibre's zoom counts
/// 512-pixel tiles.
inline constexpr double world_pixels_at_zoom_0 = 512.0;

enum class ViewScaleError : std::uint8_t { not_finite, not_positive };

/// How much of the world one screen pixel shows, in world widths: the
/// view's Mercator width over its width in pixels (docs/gui-design.md
/// section 5.4). Pixel distances become Mercator distances straight from
/// it, and the style zoom is derived from it, so picking and the radius
/// expression see the same zoom.
class ViewScale {
 public:
  /// `world_widths_per_pixel`: finite and positive.
  [[nodiscard]] static constexpr std::expected<ViewScale, ViewScaleError> make(
      double world_widths_per_pixel) noexcept {
    if (not detail::is_finite(world_widths_per_pixel)) {
      return std::unexpected{ViewScaleError::not_finite};
    }
    if (world_widths_per_pixel <= 0.0) {
      return std::unexpected{ViewScaleError::not_positive};
    }
    return ViewScale{world_widths_per_pixel};
  }

  /// The scale of a view `width` pixels wide that shows `view.width` world
  /// widths. not_positive for an empty view or one with no width.
  [[nodiscard]] static constexpr std::expected<ViewScale, ViewScaleError>
  of_view(const core::MercatorView& view, Pixels width) noexcept {
    if (width.value() == 0.0) {
      return std::unexpected{ViewScaleError::not_positive};
    }
    // width is positive here; the max only keeps MSVC 19.44 from warning
    // C4723 (potential divide by 0) about the branch above once inlined.
    return make(view.width /
                std::max(width.value(), std::numeric_limits<double>::min()));
  }

  [[nodiscard]] constexpr double world_widths_per_pixel() const noexcept {
    return value_;
  }

  /// The Mercator distance `pixels` span in this view.
  [[nodiscard]] constexpr core::MercatorDistance distance_of(
      Pixels pixels) const noexcept {
    // Both factors are finite and not negative, and only a factor above 1
    // can make the product overflow: then it is the largest distance.
    constexpr double largest = std::numeric_limits<double>::max();
    const bool overflows = value_ > 1.0 and pixels.value() > largest / value_;
    const double widths = overflows ? largest : pixels.value() * value_;
    return *core::MercatorDistance::in_world_widths(widths);
  }

  /// The style zoom of the view: log2(1 / (512 * world_widths_per_pixel)),
  /// docs/gui-design.md section 5.4's log2(widthPx / (512 * dx)). Not
  /// constexpr: std::log2 is not, on every toolchain.
  [[nodiscard]] StyleZoom zoom() const noexcept;

  friend constexpr bool operator==(ViewScale, ViewScale) = default;

 private:
  explicit constexpr ViewScale(double v) noexcept : value_{v} {}

  double value_;
};

/// What a station layer draws (docs/gui-design.md section 5.2, the draw
/// order): a filled circle (CO-OPS gauges, USGS, NDBC), an outlined circle
/// (CO-OPS prediction-only stations) or a hollow square (project
/// stations).
enum class MarkerKind : std::uint8_t { station, prediction, project };
inline constexpr std::array every_marker_kind{
    MarkerKind::station, MarkerKind::prediction, MarkerKind::project};

/// One stop of a radius table: the marker's radius at a style zoom. The
/// radius is what the marker covers, stroke included: a circle's outer
/// radius, half a square's side. The map glue subtracts the stroke for
/// MapLibre's `circle-radius`.
struct RadiusStop {
  StyleZoom zoom;
  Pixels radius;
  friend constexpr bool operator==(const RadiusStop&,
                                   const RadiusStop&) = default;
};

namespace detail {

[[nodiscard]] constexpr RadiusStop stop(double zoom, double radius) noexcept {
  return RadiusStop{.zoom = *StyleZoom::make(zoom),
                    .radius = *Pixels::make(radius)};
}

inline constexpr std::array station_radii{stop(0, 2.5), stop(4, 3.5),
                                          stop(8, 5), stop(12, 7), stop(16, 9)};
inline constexpr std::array prediction_radii{stop(0, 2), stop(4, 3), stop(8, 4),
                                             stop(12, 5.5), stop(16, 7)};
inline constexpr std::array project_radii{stop(0, 3), stop(4, 4), stop(8, 5.5),
                                          stop(12, 7.5), stop(16, 9.5)};

}  // namespace detail

/// The radius table of a marker kind: stops in increasing zoom, radii never
/// shrinking as the zoom grows (no clustering, decision 64: markers shrink
/// as the map zooms out). The style's `["interpolate", ["linear"],
/// ["zoom"], z0, r0, z1, r1, ...]` is written from these stops.
[[nodiscard]] constexpr std::span<const RadiusStop> radius_stops(
    MarkerKind kind) noexcept {
  switch (kind) {
    case MarkerKind::station:
      return detail::station_radii;
    case MarkerKind::prediction:
      return detail::prediction_radii;
    case MarkerKind::project:
      break;
  }
  return detail::project_radii;
}

/// Whether a table is one radius_stops may return: at least one stop, zooms
/// strictly increasing, radii not decreasing.
[[nodiscard]] constexpr bool is_radius_table(
    std::span<const RadiusStop> stops) noexcept {
  return not stops.empty() and
         std::ranges::adjacent_find(
             stops, [](const RadiusStop& a, const RadiusStop& b) {
               return not(a.zoom < b.zoom) or b.radius < a.radius;
             }) == stops.end();
}
static_assert(std::ranges::all_of(every_marker_kind, [](MarkerKind k) {
  return is_radius_table(radius_stops(k));
}));

/// The radius the map draws a marker of `kind` at `zoom` with: the table
/// interpolated linearly in zoom, held at the first radius below the first
/// stop and at the last above the last, as MapLibre's linear interpolate
/// does.
[[nodiscard]] constexpr Pixels marker_radius(MarkerKind kind,
                                             StyleZoom zoom) noexcept {
  const std::span<const RadiusStop> stops = radius_stops(kind);
  const auto above =
      std::ranges::upper_bound(stops, zoom, {}, &RadiusStop::zoom);
  if (above == stops.begin()) {
    return stops.front().radius;
  }
  if (above == stops.end()) {
    return stops.back().radius;
  }
  const RadiusStop& low = *(above - 1);
  const RadiusStop& high = *above;
  const double t = (zoom.value() - low.zoom.value()) /
                   (high.zoom.value() - low.zoom.value());
  const double r =
      low.radius.value() + (t * (high.radius.value() - low.radius.value()));
  // t is in [0, 1) and the radii do not decrease, so r is finite and not
  // below low's radius; clamped so rounding cannot leave the stops.
  return *Pixels::make(std::clamp(r, low.radius.value(), high.radius.value()));
}

}  // namespace mov::view
