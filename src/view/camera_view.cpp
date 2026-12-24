// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/camera_view.hpp"

#include <algorithm>
#include <cmath>
#include <expected>
#include <optional>

#include "mov/core/mercator.hpp"
#include "mov/view/view_scale.hpp"

namespace mov::view {

namespace {

/// `x` of the unwrapped Mercator plane in [0, 1), the world it repeats.
[[nodiscard]] double wrapped_x(double x) noexcept {
  // x - floor(x) may round to 1.0 (x just below an integer): x = 0 again.
  const double reduced = x - std::floor(x);
  return reduced >= 1.0 ? 0.0 : reduced;
}

/// The center (x, y) of a view `height` world widths high, y held where the
/// view meets the world's edge; nullopt where the sums overflowed (a scale
/// that shows the world smaller than a pixel).
[[nodiscard]] std::optional<core::Location> held_center(
    double x, double y, double height) noexcept {
  const double half = std::min(height / 2.0, 0.5);
  const auto p = core::MercatorPoint::make(
      {.x = wrapped_x(x), .y = std::clamp(y, half, 1.0 - half)});
  return p ? std::optional{core::from_mercator(*p)} : std::nullopt;
}

}  // namespace

std::expected<CameraView, CameraViewError> camera_view(
    const ViewCorners& corners) noexcept {
  if (corners.width.value() == 0.0 or corners.height.value() == 0.0) {
    return std::unexpected{CameraViewError::empty};
  }
  const core::MercatorPoint nw = core::to_mercator(corners.north_west);
  const core::MercatorPoint se = core::to_mercator(corners.south_east);
  if (nw.y() > se.y()) {
    return std::unexpected{CameraViewError::corners_reversed};
  }
  const double height = se.y() - nw.y();
  // Both x in [0, 1): the eastward span is in [0, 1).
  const double span =
      se.x() >= nw.x() ? se.x() - nw.x() : se.x() - nw.x() + 1.0;
  const double by_aspect =
      height * (corners.width.value() / corners.height.value());
  const double whole_worlds = std::max(0.0, std::round(by_aspect - span));
  const double width = span + whole_worlds;
  const core::MercatorView view{.center_x = nw.x() + (width / 2.0),
                                .center_y = nw.y() + (height / 2.0),
                                .width = width,
                                .height = height};
  const auto scale = ViewScale::of_view(view, corners.width);
  if (not scale) {
    return std::unexpected{CameraViewError::empty};  // no Mercator width
  }
  // Finite, its width and height not negative: of_view accepts it.
  return CameraView{
      .view = view, .box = *core::MercatorBox::of_view(view), .scale = *scale};
}

std::optional<core::MercatorPoint> mercator_at(const CameraView& view,
                                               ScreenPoint point) noexcept {
  const double per_pixel = view.scale.world_widths_per_pixel();
  const double x =
      view.view.center_x - (view.view.width / 2.0) + (point.x * per_pixel);
  const double y =
      view.view.center_y - (view.view.height / 2.0) + (point.y * per_pixel);
  const auto p = core::MercatorPoint::make({.x = wrapped_x(x), .y = y});
  if (not p) {
    return std::nullopt;  // not finite, or beyond a pole
  }
  return *p;
}

core::Location center_for(core::Location station,
                          const std::optional<ScreenRect>& free,
                          const CameraView& camera, ViewScale scale) noexcept {
  const double per_pixel_now = camera.scale.world_widths_per_pixel();
  const double map_height = camera.view.height / per_pixel_now;
  const ScreenPoint map_middle{.x = camera.view.width / per_pixel_now / 2.0,
                               .y = map_height / 2.0};
  const ScreenPoint place = free ? free->middle() : map_middle;
  const core::MercatorPoint at = core::to_mercator(station);
  const double per_pixel = scale.world_widths_per_pixel();
  return held_center(at.x() + ((map_middle.x - place.x) * per_pixel),
                     at.y() + ((map_middle.y - place.y) * per_pixel),
                     map_height * per_pixel)
      .value_or(station);
}

core::Location nearest_center_for(core::Location station,
                                  const std::optional<ScreenRect>& free,
                                  const CameraView& camera) noexcept {
  const core::MercatorView& view = camera.view;
  const double per_pixel = camera.scale.world_widths_per_pixel();
  const core::MercatorPoint at = core::to_mercator(station);
  // From the center to the station's nearest copy, in world widths.
  const double east = std::remainder(at.x() - view.center_x, 1.0);
  const double south = at.y() - view.center_y;
  const ScreenPoint place{.x = ((view.width / 2.0) + east) / per_pixel,
                          .y = ((view.height / 2.0) + south) / per_pixel};
  const ScreenPoint wanted = free ? free->nearest_to(place) : place;
  return held_center(view.center_x + ((place.x - wanted.x) * per_pixel),
                     view.center_y + ((place.y - wanted.y) * per_pixel),
                     view.height)
      .value_or(station);
}

}  // namespace mov::view
