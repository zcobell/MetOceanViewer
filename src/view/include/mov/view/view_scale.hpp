// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <compare>
#include <cstdint>
#include <expected>
#include <limits>

#include "mov/core/finite.hpp"
#include "mov/core/mercator.hpp"

/// Screen lengths, the style zoom, and the scale that turns one into the
/// other on the Mercator plane (docs/gui-design.md section 5.4). ViewScale
/// is the one conversion from pixels to Mercator distances: pick and the
/// in-view counts take it from the view, never through a zoom and back.
namespace mov::view {

enum class PixelsError : std::uint8_t { not_finite, negative };

/// A length on screen in logical (device-independent) pixels: finite and
/// not negative.
class Pixels {
 public:
  [[nodiscard]] static constexpr std::expected<Pixels, PixelsError> make(
      double pixels) noexcept {
    if (not core::is_finite(pixels)) {
      return std::unexpected{PixelsError::not_finite};
    }
    if (pixels < 0.0) {
      return std::unexpected{PixelsError::negative};
    }
    return Pixels{core::without_negative_zero(pixels)};
  }

  [[nodiscard]] constexpr double value() const noexcept { return value_; }

  friend constexpr std::strong_ordering operator<=>(Pixels a,
                                                    Pixels b) noexcept {
    return core::compare_finite(a.value_, b.value_);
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
    if (not core::is_finite(zoom)) {
      return std::unexpected{StyleZoomError::not_finite};
    }
    return StyleZoom{core::without_negative_zero(zoom)};
  }

  [[nodiscard]] constexpr double value() const noexcept { return value_; }

  friend constexpr std::strong_ordering operator<=>(StyleZoom a,
                                                    StyleZoom b) noexcept {
    return core::compare_finite(a.value_, b.value_);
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
/// it (distance_of), and the style zoom is derived from it (zoom), so
/// picking and the radius expression see the same zoom.
class ViewScale {
 public:
  /// `world_widths_per_pixel`: finite and positive.
  [[nodiscard]] static constexpr std::expected<ViewScale, ViewScaleError> make(
      double world_widths_per_pixel) noexcept {
    if (not core::is_finite(world_widths_per_pixel)) {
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

  /// The Mercator distance `pixels` span in this view: pixels times
  /// world_widths_per_pixel. Total: a product past the largest double (only
  /// possible with a factor above 1) is the largest distance.
  [[nodiscard]] constexpr core::MercatorDistance distance_of(
      Pixels pixels) const noexcept {
    constexpr double largest = std::numeric_limits<double>::max();
    const bool overflows = value_ > 1.0 and pixels.value() > largest / value_;
    const double widths = overflows ? largest : pixels.value() * value_;
    return *core::MercatorDistance::in_world_widths(widths);
  }

  /// The scale `levels` zoom levels further in (out when negative): each
  /// halves it. not_finite or not_positive for a zoom no map has.
  [[nodiscard]] std::expected<ViewScale, ViewScaleError> zoomed_in(
      double levels) const noexcept;

  /// The style zoom of the view: log2(1 / (512 * world_widths_per_pixel)),
  /// docs/gui-design.md section 5.4's log2(widthPx / (512 * dx)). Not
  /// constexpr: std::log2 is not, on every toolchain.
  [[nodiscard]] StyleZoom zoom() const noexcept;

  friend constexpr bool operator==(ViewScale, ViewScale) = default;

 private:
  explicit constexpr ViewScale(double v) noexcept : value_{v} {}

  double value_;
};

}  // namespace mov::view
