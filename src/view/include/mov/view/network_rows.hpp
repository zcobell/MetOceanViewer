// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"

/// The Data tab's "Observation networks" (docs/gui-design.md sections 5.2
/// and 6.6): one row per catalog provider with a switch for all its types,
/// and under it one row per station type with its own switch. The rows,
/// their labels and what a switch does to the shown types.
namespace mov::view {

/// A catalog provider and its name as the Data tab shows it.
struct NetworkInfo {
  core::DataSource source;
  std::string_view label;
};

/// The catalog providers, in the order the Data tab lists them.
inline constexpr std::array network_table{
    NetworkInfo{.source = core::DataSource::noaa_coops, .label = "NOAA CO-OPS"},
    NetworkInfo{.source = core::DataSource::usgs, .label = "USGS"},
    NetworkInfo{.source = core::DataSource::ndbc, .label = "NDBC"},
};

/// A station type's name as its Data tab row shows it (the table of
/// section 5.2).
[[nodiscard]] constexpr std::string_view label(core::StationType t) noexcept {
  // No default label: a new type does not compile until it is given one.
  switch (t) {
    case core::StationType::coops_water_level:
      return "Water level";
    case core::StationType::coops_met:
      return "Meteorological";
    case core::StationType::coops_air_gap:
      return "Air gap";
    case core::StationType::coops_predictions:
      return "Tide predictions";
    case core::StationType::usgs_stream:
      return "Stream gauges";
    case core::StationType::ndbc_buoy:
      return "Buoys";
    case core::StationType::ndbc_fixed:
      break;
  }
  return "Fixed stations";
}

/// One row: a provider's (`type` empty) or one of its types'.
struct NetworkRow {
  core::DataSource source;
  std::optional<core::StationType> type;
  friend constexpr bool operator==(const NetworkRow&,
                                   const NetworkRow&) = default;
};

/// Every row, top to bottom: each provider of network_table, then its
/// types in the order of core's type table.
inline constexpr auto network_rows = [] {
  std::array<NetworkRow, network_table.size() + core::every_station_type.size()>
      rows{};
  std::size_t i = 0;
  for (const NetworkInfo& network : network_table) {
    rows[i++] = NetworkRow{.source = network.source, .type = std::nullopt};
    for (const core::StationTypeInfo& row : core::station_type_table) {
      if (row.source == network.source) {
        rows[i++] = NetworkRow{.source = network.source, .type = row.type};
      }
    }
  }
  return rows;
}();

/// The row's label: its type's, or its provider's.
[[nodiscard]] constexpr std::string_view label(const NetworkRow& row) noexcept {
  if (row.type) {
    return label(*row.type);
  }
  // Every provider row comes from network_table.
  return std::ranges::find(network_table, row.source, &NetworkInfo::source)
      ->label;
}

/// The provider's types, as a set.
[[nodiscard]] constexpr core::TypeSet types_of(core::DataSource s) noexcept {
  return std::ranges::fold_left(
      core::every_station_type, core::TypeSet{},
      [s](core::TypeSet set, core::StationType t) {
        return core::source_of(t) == s ? set | core::TypeSet{t} : set;
      });
}

/// `shown` with `types` on, or off.
[[nodiscard]] constexpr core::TypeSet with_types(core::TypeSet shown,
                                                 core::TypeSet types,
                                                 bool on) noexcept {
  if (on) {
    return shown | types;
  }
  return std::ranges::fold_left(core::every_station_type, core::TypeSet{},
                                [&](core::TypeSet set, core::StationType t) {
                                  return shown.contains(t) and
                                                 not types.contains(t)
                                             ? set | core::TypeSet{t}
                                             : set;
                                });
}

/// How much of a provider the shown types cover: its switch reads on for
/// `all`, off for `none`, and shows a mixed state for `some`.
enum class Coverage : std::uint8_t { none, some, all };

[[nodiscard]] constexpr Coverage coverage(core::TypeSet shown,
                                          core::DataSource s) noexcept {
  const core::TypeSet own = types_of(s);
  const core::TypeSet on = shown & own;
  if (on.empty()) {
    return Coverage::none;
  }
  return on == own ? Coverage::all : Coverage::some;
}

/// The shown types after the user flips a row's switch to `on`: a type row
/// turns its type on or off; a provider row turns all its types on or off.
[[nodiscard]] constexpr core::TypeSet toggled(core::TypeSet shown,
                                              const NetworkRow& row,
                                              bool on) noexcept {
  return with_types(
      shown, row.type ? core::TypeSet{*row.type} : types_of(row.source), on);
}

namespace detail {

[[nodiscard]] constexpr bool valid_network_rows() noexcept {
  // Each type once, under its own provider's row.
  std::optional<core::DataSource> current;
  std::size_t types = 0;
  for (const NetworkRow& row : network_rows) {
    if (not row.type) {
      current = row.source;
      continue;
    }
    if (current != row.source or core::source_of(*row.type) != row.source) {
      return false;
    }
    ++types;
  }
  return types == core::every_station_type.size();
}
static_assert(valid_network_rows());

}  // namespace detail

}  // namespace mov::view
