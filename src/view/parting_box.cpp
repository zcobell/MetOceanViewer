// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/parting_box.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/view/project_summary.hpp"
#include "mov/view/view_scale.hpp"

namespace mov::view {

std::optional<GeoBounds> parting_box(std::span<const core::Location> stations) {
  if (stations.empty()) {
    return std::nullopt;
  }
  const auto [south, north] =
      std::ranges::minmax(stations, {}, &core::Location::lat);
  const auto [west, east] =
      std::ranges::minmax(stations, {}, &core::Location::lon);
  const auto south_west =
      core::Location::make({.lat = south.lat(), .lon = west.lon()});
  const auto north_east =
      core::Location::make({.lat = north.lat(), .lon = east.lon()});
  if (not south_west or not north_east) {
    return std::nullopt;
  }
  const core::MercatorPoint low = core::to_mercator(*south_west);
  const core::MercatorPoint high = core::to_mercator(*north_east);
  const double width = high.x() - low.x();
  // Mercator's y grows southward.
  const double height = low.y() - high.y();
  const double world =
      world_pixels_at_zoom_0 * std::exp2(closest_flight.value());
  const bool wraps = width > 0.5;
  if (wraps or std::max(width, height) * world < parted.value()) {
    return std::nullopt;
  }
  return GeoBounds{.south_west = *south_west, .north_east = *north_east};
}

}  // namespace mov::view
