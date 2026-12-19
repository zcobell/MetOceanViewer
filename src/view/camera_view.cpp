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
  // x - floor(x) may round to 1.0 (x just below an integer): x = 0 again.
  const double reduced = x - std::floor(x);
  const auto p = core::MercatorPoint::make(
      {.x = reduced >= 1.0 ? 0.0 : reduced, .y = y});
  if (not p) {
    return std::nullopt;  // not finite, or beyond a pole
  }
  return *p;
}

}  // namespace mov::view
