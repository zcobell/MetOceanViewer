// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <optional>

#include "mov/core/geo.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"

/// What the Data tab says of a project layer and where Zoom to goes
/// (docs/gui-design.md sections 4.9 and 6.6), from the file's table.
namespace mov::view {

/// The first and the last time of a layer's samples, both included:
/// first <= last.
struct TimeSpan {
  core::Time first;
  core::Time last;
  friend constexpr bool operator==(const TimeSpan&, const TimeSpan&) = default;
};

/// The box that holds a layer's stations: the least and the greatest
/// latitude and longitude. A layer across the antimeridian gets the box
/// the long way round (west of -170 to east of 170), which Zoom to shows
/// whole; acceptable for Phase 4's station files.
struct GeoBounds {
  core::Location south_west;
  core::Location north_east;
  friend constexpr bool operator==(const GeoBounds&,
                                   const GeoBounds&) = default;
};

struct ProjectSummary {
  std::size_t stations;
  /// None when no station has a time.
  std::optional<TimeSpan> span;
  /// None for a layer without stations.
  std::optional<GeoBounds> bounds;
  friend constexpr bool operator==(const ProjectSummary&,
                                   const ProjectSummary&) = default;
};

/// `table`'s summary: O(stations + times).
[[nodiscard]] ProjectSummary summarize(const core::StationTable& table);

}  // namespace mov::view
