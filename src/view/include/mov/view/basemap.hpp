// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "mov/core/enum_table.hpp"

/// The basemaps the map can show (docs/gui-design.md section 5.1, decisions
/// 61, 81 and 111): the service each comes from, their style URLs and the
/// attribution their terms require, which one the map shows for a theme and
/// the user's choice, and the size of the tile cache they fill (decision
/// 86).
namespace mov::view {

/// Where a basemap's style and tiles come from. Each service is one map
/// plugin, made with its own parameters (service_table): a switch between
/// services makes the map again; a switch within one sets the map type.
enum class BasemapService : std::uint8_t {
  /// OpenFreeMap: keyless, the default (decision 81).
  openfreemap,
  /// Mapbox, with the user's own access token (decision 111).
  mapbox,
};
inline constexpr std::array every_basemap_service{BasemapService::openfreemap,
                                                  BasemapService::mapbox};

/// What a service's map plugin needs.
struct BasemapServiceInfo {
  BasemapService service;
  /// The name the settings and messages use.
  std::string_view name;
  /// The user's access token for the service is required: without one the
  /// service cannot be shown (resolve_basemap).
  bool needs_access_token;
  /// Its tiles may be kept in the disk cache (`map/tileCacheMiB`, decision
  /// 86). Mapbox's terms allow a device cache of 30 days at most (Product
  /// Terms 2.8.1), which MapLibre's size-bounded cache does not enforce, so
  /// Mapbox's map keeps its tiles in memory for the session only (§5.1).
  /// The map's plugin takes its cache parameters from this
  /// (MapSettings::diskCache).
  bool disk_cache;
};

inline constexpr std::array basemap_service_table{
    BasemapServiceInfo{.service = BasemapService::openfreemap,
                       .name = "OpenFreeMap",
                       .needs_access_token = false,
                       .disk_cache = true},
    BasemapServiceInfo{.service = BasemapService::mapbox,
                       .name = "Mapbox",
                       .needs_access_token = true,
                       .disk_cache = false},
};
static_assert(core::indexed_by_enumerator(basemap_service_table,
                                          &BasemapServiceInfo::service) and
              basemap_service_table.size() == every_basemap_service.size());

/// The service's row.
[[nodiscard]] constexpr const BasemapServiceInfo& info(
    BasemapService service) noexcept {
  return basemap_service_table[static_cast<std::size_t>(service)];
}

/// A basemap the user can pick.
enum class Basemap : std::uint8_t {
  /// OpenFreeMap "positron": the light theme's.
  positron,
  /// OpenFreeMap "dark": the dark theme's.
  dark,
  /// OpenFreeMap "liberty": the skeleton's, in colour; the user's pick only.
  liberty,
  /// Mapbox "light" and "dark", following the theme (decision 61).
  mapbox,
};
inline constexpr std::array every_basemap{Basemap::positron, Basemap::dark,
                                          Basemap::liberty, Basemap::mapbox};

/// One part of a basemap's attribution: its text, plain, and the page it
/// links to.
struct AttributionLink {
  std::string_view text;
  std::string_view url;
};

/// A logo a basemap's terms require beside its attribution.
struct BasemapLogo {
  /// An image's file name in the app's QML module (images/).
  std::string_view file;
  /// What it shows, for the accessibility tree.
  std::string_view name;
  friend constexpr bool operator==(const BasemapLogo&,
                                   const BasemapLogo&) = default;
};

/// One row of the basemap table.
struct BasemapInfo {
  Basemap basemap;
  BasemapService service;
  /// The `map/basemap` setting's value for it.
  std::string_view setting_value;
  /// The name a picker shows.
  std::string_view name;
  /// Its MapLibre style in the light theme.
  std::string_view light_style;
  /// In the dark theme: light_style again for a basemap that keeps its look
  /// in both.
  std::string_view dark_style;
  /// What its terms and data licenses require on screen, in order.
  std::span<const AttributionLink> attribution;
  /// The logo its terms require beside the attribution, or none.
  std::optional<BasemapLogo> logo;
};

namespace detail {
inline constexpr std::array openfreemap_attribution{
    AttributionLink{.text = "© OpenFreeMap", .url = "https://openfreemap.org"},
    AttributionLink{.text = "© OpenMapTiles",
                    .url = "https://www.openmaptiles.org/"},
    AttributionLink{.text = "© OpenStreetMap contributors",
                    .url = "https://www.openstreetmap.org/copyright"},
};
/// Mapbox Product Terms (2026-10-20) 1.4.1 and 1.4.2: "© Mapbox", "©
/// OpenStreetMap" and, on a Mapbox map, "Improve this map" at the lower
/// right, each with the link the terms name; and the Mapbox logo.
inline constexpr std::array mapbox_attribution{
    AttributionLink{.text = "© Mapbox",
                    .url = "https://www.mapbox.com/about/maps"},
    AttributionLink{.text = "© OpenStreetMap",
                    .url = "https://www.openstreetmap.org/about"},
    AttributionLink{.text = "Improve this map",
                    .url = "https://www.mapbox.com/map-feedback"},
};
}  // namespace detail

/// The basemaps, in enumerator order. Mapbox's are its classic light and
/// dark styles, v10, the ones MapLibre Native's own Mapbox configuration
/// lists (`mapbox://` URLs: the plugin's Mapbox provider resolves them and
/// adds the token).
inline constexpr std::array basemap_table{
    BasemapInfo{.basemap = Basemap::positron,
                .service = BasemapService::openfreemap,
                .setting_value = "positron",
                .name = "Positron",
                .light_style = "https://tiles.openfreemap.org/styles/positron",
                .dark_style = "https://tiles.openfreemap.org/styles/positron",
                .attribution = detail::openfreemap_attribution,
                .logo = std::nullopt},
    BasemapInfo{.basemap = Basemap::dark,
                .service = BasemapService::openfreemap,
                .setting_value = "dark",
                .name = "Dark",
                .light_style = "https://tiles.openfreemap.org/styles/dark",
                .dark_style = "https://tiles.openfreemap.org/styles/dark",
                .attribution = detail::openfreemap_attribution,
                .logo = std::nullopt},
    BasemapInfo{.basemap = Basemap::liberty,
                .service = BasemapService::openfreemap,
                .setting_value = "liberty",
                .name = "Liberty",
                .light_style = "https://tiles.openfreemap.org/styles/liberty",
                .dark_style = "https://tiles.openfreemap.org/styles/liberty",
                .attribution = detail::openfreemap_attribution,
                .logo = std::nullopt},
    BasemapInfo{.basemap = Basemap::mapbox,
                .service = BasemapService::mapbox,
                .setting_value = "mapbox",
                .name = "Mapbox",
                .light_style = "mapbox://styles/mapbox/light-v10",
                .dark_style = "mapbox://styles/mapbox/dark-v10",
                .attribution = detail::mapbox_attribution,
                .logo = BasemapLogo{.file = "mapbox-logo.svg",
                                    .name = "Mapbox logo"}},
};
static_assert(core::indexed_by_enumerator(basemap_table,
                                          &BasemapInfo::basemap) and
              basemap_table.size() == every_basemap.size());

/// The basemap's row.
[[nodiscard]] constexpr const BasemapInfo& info(Basemap basemap) noexcept {
  return basemap_table[static_cast<std::size_t>(basemap)];
}

/// The basemap's style in the theme: `dark` or light.
[[nodiscard]] constexpr std::string_view style_of(Basemap basemap,
                                                  bool dark) noexcept {
  const BasemapInfo& row = info(basemap);
  return dark ? row.dark_style : row.light_style;
}

/// A service's styles, each once, in the table's order (a row's light style
/// before its dark one): the plugin's `maplibre.map.styles`, one map type
/// each.
struct ServiceStyles {
  std::array<std::string_view, 2 * basemap_table.size()> styles{};
  std::size_t count = 0;

  [[nodiscard]] constexpr std::span<const std::string_view> list()
      const noexcept {
    return std::span{styles}.first(count);
  }
};

[[nodiscard]] constexpr ServiceStyles service_styles(
    BasemapService service) noexcept {
  ServiceStyles out;
  const auto add = [&out](std::string_view style) {
    for (const std::string_view seen : out.list()) {
      if (seen == style) {
        return;
      }
    }
    out.styles[out.count] = style;
    ++out.count;
  };
  for (const BasemapInfo& row : basemap_table) {
    if (row.service == service) {
      add(row.light_style);
      add(row.dark_style);
    }
  }
  return out;
}

/// The basemap's place, in the theme, among its service's map types
/// (service_styles).
[[nodiscard]] constexpr std::size_t map_type_index(Basemap basemap,
                                                   bool dark) noexcept {
  const std::string_view style = style_of(basemap, dark);
  const ServiceStyles styles = service_styles(info(basemap).service);
  std::size_t index = 0;
  while (index < styles.count and styles.styles[index] != style) {
    ++index;
  }
  return index;
}

/// What decides the basemap shown.
struct BasemapInputs {
  /// The user's choice (`map/basemap`), or none: follow the theme.
  std::optional<Basemap> chosen;
  /// The theme is dark.
  bool dark = false;
  /// The map has an access token it may use (§5.1), for a service that
  /// needs one.
  bool access_token_usable = false;
};

/// The basemap the map shows (decision 61): the user's choice when there is
/// one, else the theme's, positron when light and dark when dark. A choice
/// whose service needs an access token is shown only while the map has one
/// it may use; without it the map shows the theme's basemap.
[[nodiscard]] constexpr Basemap resolve_basemap(
    const BasemapInputs& inputs) noexcept {
  const Basemap theme = inputs.dark ? Basemap::dark : Basemap::positron;
  if (not inputs.chosen) {
    return theme;
  }
  if (info(info(*inputs.chosen).service).needs_access_token and
      not inputs.access_token_usable) {
    return theme;
  }
  return *inputs.chosen;
}

}  // namespace mov::view
