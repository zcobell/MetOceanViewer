// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/project_summary.hpp"

#include <algorithm>
#include <optional>
#include <ranges>
#include <span>

#include "mov/core/geo.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/view/time_span.hpp"

namespace mov::view {

namespace {

/// The span of one station's times, which increase; nullopt without one.
std::optional<TimeSpan> span_of(std::span<const core::Time> times) {
  return times.empty() ? std::nullopt
                       : std::optional{TimeSpan{.first = times.front(),
                                                .last = times.back()}};
}

/// The smallest box that holds both; nullopt (no station) is the identity.
std::optional<GeoBounds> join(const std::optional<GeoBounds>& a,
                              const std::optional<GeoBounds>& b) {
  if (not a or not b) {
    return a ? a : b;
  }
  // Each coordinate comes from a valid Location, so any mix of them is one
  // too.
  return GeoBounds{
      .south_west = *core::Location::make(
          {.lat = std::min(a->south_west.lat(), b->south_west.lat()),
           .lon = std::min(a->south_west.lon(), b->south_west.lon())}),
      .north_east = *core::Location::make(
          {.lat = std::max(a->north_east.lat(), b->north_east.lat()),
           .lon = std::max(a->north_east.lon(), b->north_east.lon())})};
}

}  // namespace

ProjectSummary summarize(const core::StationTable& table) {
  const auto spans =
      table.stations() | std::views::transform([&table](core::StationIndex i) {
        return span_of(table.times(i));
      });
  const auto places =
      table.stations() | std::views::transform([&table](core::StationIndex i) {
        const core::Location at = table.station(i).location;
        return std::optional{GeoBounds{.south_west = at, .north_east = at}};
      });
  return ProjectSummary{
      .stations = table.size(),
      .span = std::ranges::fold_left(
          spans, std::optional<TimeSpan>{},
          [](const auto& a, const auto& b) { return join(a, b); }),
      .bounds = std::ranges::fold_left(
          places, std::optional<GeoBounds>{},
          [](const auto& a, const auto& b) { return join(a, b); })};
}

}  // namespace mov::view
