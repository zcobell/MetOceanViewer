// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/station_table.hpp"
#include "mov/view/time_span.hpp"

/// What the Data panel says of a project layer and where Zoom to goes
/// (docs/gui-design.md sections 4.9 and 6.6), from the file's table.
namespace mov::view {

/// The box that holds a layer's stations: the least and the greatest
/// latitude and longitude. A layer across the antimeridian gets the box
/// the long way round (west of -170 to east of 170), which Zoom to shows
/// whole.
struct GeoBounds {
  core::Location south_west;
  core::Location north_east;
  friend constexpr bool operator==(const GeoBounds&,
                                   const GeoBounds&) = default;
};

/// The smallest box that holds both; nullopt, for no station, adds nothing.
[[nodiscard]] std::optional<GeoBounds> join(const std::optional<GeoBounds>& a,
                                            const std::optional<GeoBounds>& b);
/// The box of one place.
[[nodiscard]] constexpr GeoBounds box_of(core::Location at) noexcept {
  return {.south_west = at, .north_east = at};
}

struct ProjectSummary {
  std::size_t stations;
  /// None when no station has a time.
  std::optional<TimeSpan> span;
  /// None for a layer without stations.
  std::optional<GeoBounds> bounds;
  friend constexpr bool operator==(const ProjectSummary&,
                                   const ProjectSummary&) = default;
};

/// `table`'s summary: O(stations).
[[nodiscard]] ProjectSummary summarize(const core::StationTable& table);

/// A value of a column, and the station it was read at.
struct ValueAt {
  double value;
  core::StationIndex station;
  friend constexpr bool operator==(const ValueAt&, const ValueAt&) = default;
};
/// A column's lowest and highest value over all stations, the first station's
/// where several have it.
struct ColumnExtremes {
  ValueAt lowest;
  ValueAt highest;
  friend constexpr bool operator==(const ColumnExtremes&,
                                   const ColumnExtremes&) = default;
};
/// The extremes of each column of `table`, in the schema's order; nullopt for
/// one without a value. O(values): run it on the pool.
[[nodiscard]] std::vector<std::optional<ColumnExtremes>> column_extremes(
    const core::StationTable& table);

}  // namespace mov::view
