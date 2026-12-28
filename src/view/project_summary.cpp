// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/project_summary.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/time_span.hpp"

namespace mov::view {

namespace {

/// The span of one station's times, which increase; nullopt without one.
std::optional<TimeSpan> span_of(std::span<const core::Time> times) {
  return times.empty() ? std::nullopt
                       : std::optional{TimeSpan{.first = times.front(),
                                                .last = times.back()}};
}

/// The lower lowest and the higher highest; `a`'s where they are equal.
/// nullopt, for no value, is the identity.
std::optional<ColumnExtremes> join(const std::optional<ColumnExtremes>& a,
                                   const std::optional<ColumnExtremes>& b) {
  if (not a or not b) {
    return a ? a : b;
  }
  return ColumnExtremes{
      .lowest = std::ranges::min(a->lowest, b->lowest, {}, &ValueAt::value),
      .highest = b->highest.value > a->highest.value ? b->highest : a->highest};
}

}  // namespace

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

ProjectSummary summarize(const core::StationTable& table) {
  const auto spans =
      table.stations() | std::views::transform([&table](core::StationIndex i) {
        return span_of(table.times(i));
      });
  const auto places =
      table.stations() | std::views::transform([&table](core::StationIndex i) {
        return std::optional{box_of(table.station(i).location)};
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

std::vector<std::optional<ColumnExtremes>> column_extremes(
    const core::StationTable& table) {
  const auto at_station = [&table](core::ColumnIndex k) {
    return [&table, k](core::StationIndex i) {
      return core::summarize(table.times(i), table.column(i, k))
          .summary()
          .transform([i](const auto& summary) {
            return ColumnExtremes{
                .lowest = {.value = summary.min().value, .station = i},
                .highest = {.value = summary.max().value, .station = i}};
          });
    };
  };
  return core::to_vector(
      std::views::iota(std::size_t{0}, table.schema().size()) |
      std::views::transform([&](std::size_t k) {
        return std::ranges::fold_left(
            table.stations() |
                std::views::transform(at_station(core::ColumnIndex{k})),
            std::optional<ColumnExtremes>{},
            [](const auto& a, const auto& b) { return join(a, b); });
      }));
}

}  // namespace mov::view
