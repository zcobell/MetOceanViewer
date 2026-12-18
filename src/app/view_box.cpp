// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/view_box.hpp"

#include <optional>

#include "mov/app/geo_point.hpp"
#include "mov/core/geo.hpp"
#include "mov/view/camera_view.hpp"
#include "mov/view/view_scale.hpp"

namespace mov::app {

namespace {

[[nodiscard]] std::optional<core::Location> location_of(GeoPoint p) {
  auto made = core::Location::make({.lat = p.lat, .lon = p.lon});
  return made ? std::optional{*made} : std::nullopt;
}

[[nodiscard]] std::optional<view::Pixels> pixels_of(double v) {
  auto made = view::Pixels::make(v);
  return made ? std::optional{*made} : std::nullopt;
}

}  // namespace

std::optional<view::ViewCorners> corners_of(const ViewBox& box) {
  const auto nw = location_of(box.north_west);
  const auto se = location_of(box.south_east);
  const auto width = pixels_of(box.width_px);
  const auto height = pixels_of(box.height_px);
  if (not nw or not se or not width or not height) {
    return std::nullopt;
  }
  return view::ViewCorners{
      .north_west = *nw, .south_east = *se, .width = *width, .height = *height};
}

}  // namespace mov::app
