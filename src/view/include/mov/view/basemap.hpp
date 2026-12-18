// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>

#include "mov/core/enum_table.hpp"

/// The basemaps the map can show (docs/gui-design.md section 5.1, decisions
/// 61 and 81): their style URLs and the attribution their data licenses
/// require, which one the map shows for a theme and the user's choice, and
/// the size of the tile cache they fill (decision 86).
namespace mov::view {

/// A basemap the user can pick. The map's plugin lists every one of them,
/// in this order, as its map types (`maplibre.map.styles`), so a switch
/// sets the active map type and never recreates the map.
enum class Basemap : std::uint8_t {
  /// OpenFreeMap "positron": the light theme's.
  positron,
  /// OpenFreeMap "dark": the dark theme's.
  dark,
  /// OpenFreeMap "liberty": the skeleton's, in colour; the user's pick only.
  liberty,
};
inline constexpr std::array every_basemap{Basemap::positron, Basemap::dark,
                                          Basemap::liberty};

/// One row of the basemap table.
struct BasemapInfo {
  Basemap basemap;
  /// The `map/basemap` setting's token.
  std::string_view token;
  /// The name a picker shows.
  std::string_view name;
  /// Its MapLibre style. Keyless: OpenFreeMap's styles need no token.
  std::string_view style_url;
  /// What its data licenses require on screen, as plain text.
  std::string_view attribution;
};

namespace detail {
inline constexpr std::string_view openfreemap_attribution =
    "© OpenFreeMap © OpenMapTiles © OpenStreetMap contributors";
}  // namespace detail

/// The basemaps, in enumerator order: a basemap's map type is its row.
inline constexpr std::array basemap_table{
    BasemapInfo{.basemap = Basemap::positron,
                .token = "positron",
                .name = "Positron",
                .style_url = "https://tiles.openfreemap.org/styles/positron",
                .attribution = detail::openfreemap_attribution},
    BasemapInfo{.basemap = Basemap::dark,
                .token = "dark",
                .name = "Dark",
                .style_url = "https://tiles.openfreemap.org/styles/dark",
                .attribution = detail::openfreemap_attribution},
    BasemapInfo{.basemap = Basemap::liberty,
                .token = "liberty",
                .name = "Liberty",
                .style_url = "https://tiles.openfreemap.org/styles/liberty",
                .attribution = detail::openfreemap_attribution},
};
static_assert(core::indexed_by_enumerator(basemap_table,
                                          &BasemapInfo::basemap) and
              basemap_table.size() == every_basemap.size());

/// The basemap's row.
[[nodiscard]] constexpr const BasemapInfo& info(Basemap basemap) noexcept {
  return basemap_table[static_cast<std::size_t>(basemap)];
}

/// The basemap's place in the plugin's list of map types.
[[nodiscard]] constexpr std::size_t map_type_index(Basemap basemap) noexcept {
  return static_cast<std::size_t>(basemap);
}

/// The basemap the map shows (decision 61): the user's choice when there is
/// one (`map/basemap`), else the theme's, positron when light and dark when
/// dark.
[[nodiscard]] constexpr Basemap resolve_basemap(std::optional<Basemap> chosen,
                                                bool dark) noexcept {
  return chosen.value_or(dark ? Basemap::dark : Basemap::positron);
}

/// The most the map plugin's tile cache may hold, in bytes, for the
/// `map/tileCacheMiB` setting: `mib` MiB, at most the largest value the
/// plugin reads. MapLibre Native Qt parses `maplibre.cache.size` with
/// QString::toInt (src/location/qt_mapping_engine.cpp at c3485f3a), so a
/// size of 2 GiB or more is refused there and MapLibre's 50 MiB default
/// used instead; the cap keeps the user's size as near as the plugin allows.
[[nodiscard]] constexpr std::int64_t tile_cache_bytes(
    std::int32_t mib) noexcept {
  constexpr std::int64_t mebibyte = std::int64_t{1} << 20;
  constexpr std::int64_t plugin_max = std::numeric_limits<std::int32_t>::max();
  const std::int64_t bytes = std::int64_t{mib} * mebibyte;
  return bytes < 0 ? 0 : bytes > plugin_max ? plugin_max : bytes;
}

}  // namespace mov::view
