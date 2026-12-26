// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/project_summary.hpp"

#include <algorithm>
#include <optional>
#include <span>

#include "mov/core/geo.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"

namespace mov::view {

ProjectSummary summarize(const core::StationTable& table) {
  std::optional<TimeSpan> span;
  std::optional<GeoBounds> bounds;
  for (const core::StationIndex i : table.stations()) {
    const std::span<const core::Time> times = table.times(i);
    if (not times.empty()) {  // increasing, as the table's all are
      span = span ? TimeSpan{.first = std::min(span->first, times.front()),
                             .last = std::max(span->last, times.back())}
                  : TimeSpan{.first = times.front(), .last = times.back()};
    }
    const core::Location at = table.station(i).location;
    if (not bounds) {
      bounds = GeoBounds{.south_west = at, .north_east = at};
      continue;
    }
    // Each coordinate comes from a valid Location, so any mix of them is
    // one too.
    bounds =
        GeoBounds{.south_west = *core::Location::make(
                      {.lat = std::min(bounds->south_west.lat(), at.lat()),
                       .lon = std::min(bounds->south_west.lon(), at.lon())}),
                  .north_east = *core::Location::make(
                      {.lat = std::max(bounds->north_east.lat(), at.lat()),
                       .lon = std::max(bounds->north_east.lon(), at.lon())})};
  }
  return ProjectSummary{
      .stations = table.size(), .span = span, .bounds = bounds};
}

}  // namespace mov::view
