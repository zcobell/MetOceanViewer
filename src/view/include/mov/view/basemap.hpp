// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "mov/core/enum_table.hpp"

/// The basemaps the map can show (docs/gui-design.md section 5.1, decisions
/// 61, 81, 111 and 148): the service each comes from, their style URLs and the
/// attribution their terms require, what the user chooses among (map_styles),
/// which one the map shows for a theme and the user's choice, and the size of
/// the tile cache they fill (decision 86).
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

/// A basemap the map can show. The user picks among map_styles.
enum class Basemap : std::uint8_t {
  /// OpenFreeMap "positron": the light theme's.
  positron,
  /// OpenFreeMap "dark": the dark theme's.
  dark,
  /// OpenFreeMap "liberty": the skeleton's, in color; the user's pick only.
  liberty,
  /// Mapbox "light" and "dark", following the theme (decision 61).
  mapbox,
  /// Mapbox "streets": roads and places, in color.
  mapbox_streets,
  /// Mapbox "outdoors": terrain, trails and contours.
  mapbox_outdoors,
  /// Mapbox "satellite": imagery alone.
  mapbox_satellite,
  /// Mapbox "satellite-streets": imagery under roads and place names.
  mapbox_satellite_streets,
};
inline constexpr std::array every_basemap{
    Basemap::positron,         Basemap::dark,
    Basemap::liberty,          Basemap::mapbox,
    Basemap::mapbox_streets,   Basemap::mapbox_outdoors,
    Basemap::mapbox_satellite, Basemap::mapbox_satellite_streets};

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
  /// Its MapLibre style in the light theme.
  std::string_view light_style;
  /// In the dark theme: light_style again for a basemap that keeps its look
  /// in both.
  std::string_view dark_style;
  /// Its ground is satellite imagery, of any color and brightness: the
  /// marks over it are drawn for that, whatever the theme (section 5.1).
  bool imagery;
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
inline constexpr AttributionLink mapbox_link{
    .text = "© Mapbox", .url = "https://www.mapbox.com/about/maps"};
inline constexpr AttributionLink mapbox_osm_link{
    .text = "© OpenStreetMap", .url = "https://www.openstreetmap.org/about"};
inline constexpr AttributionLink mapbox_feedback_link{
    .text = "Improve this map", .url = "https://www.mapbox.com/map-feedback"};
inline constexpr BasemapLogo mapbox_logo{.file = "mapbox-logo.svg",
                                         .name = "Mapbox logo"};
inline constexpr std::array mapbox_attribution{mapbox_link, mapbox_osm_link,
                                               mapbox_feedback_link};
/// A satellite style must credit Maxar as well
/// (https://docs.mapbox.com/help/getting-started/attribution/, 2026-12-27).
inline constexpr std::array mapbox_satellite_attribution{
    mapbox_link, mapbox_osm_link,
    AttributionLink{.text = "© Maxar", .url = "https://www.maxar.com/"},
    mapbox_feedback_link};
}  // namespace detail

/// The basemaps, in enumerator order, a service's together (starts_service).
/// Mapbox's are its classic styles in the versions that MapLibre Native's own
/// Mapbox configuration lists (TileServerOptions::MapboxConfiguration); later
/// ones have not been tried with it. The plugin's Mapbox provider
/// resolves their `mapbox://` URLs and adds the token.
inline constexpr std::array basemap_table{
    BasemapInfo{.basemap = Basemap::positron,
                .service = BasemapService::openfreemap,
                .setting_value = "positron",
                .light_style = "https://tiles.openfreemap.org/styles/positron",
                .dark_style = "https://tiles.openfreemap.org/styles/positron",
                .imagery = false,
                .attribution = detail::openfreemap_attribution,
                .logo = std::nullopt},
    BasemapInfo{.basemap = Basemap::dark,
                .service = BasemapService::openfreemap,
                .setting_value = "dark",
                .light_style = "https://tiles.openfreemap.org/styles/dark",
                .dark_style = "https://tiles.openfreemap.org/styles/dark",
                .imagery = false,
                .attribution = detail::openfreemap_attribution,
                .logo = std::nullopt},
    BasemapInfo{.basemap = Basemap::liberty,
                .service = BasemapService::openfreemap,
                .setting_value = "liberty",
                .light_style = "https://tiles.openfreemap.org/styles/liberty",
                .dark_style = "https://tiles.openfreemap.org/styles/liberty",
                .imagery = false,
                .attribution = detail::openfreemap_attribution,
                .logo = std::nullopt},
    BasemapInfo{.basemap = Basemap::mapbox,
                .service = BasemapService::mapbox,
                .setting_value = "mapbox",
                .light_style = "mapbox://styles/mapbox/light-v10",
                .dark_style = "mapbox://styles/mapbox/dark-v10",
                .imagery = false,
                .attribution = detail::mapbox_attribution,
                .logo = detail::mapbox_logo},
    BasemapInfo{.basemap = Basemap::mapbox_streets,
                .service = BasemapService::mapbox,
                .setting_value = "mapboxStreets",
                .light_style = "mapbox://styles/mapbox/streets-v11",
                .dark_style = "mapbox://styles/mapbox/streets-v11",
                .imagery = false,
                .attribution = detail::mapbox_attribution,
                .logo = detail::mapbox_logo},
    BasemapInfo{.basemap = Basemap::mapbox_outdoors,
                .service = BasemapService::mapbox,
                .setting_value = "mapboxOutdoors",
                .light_style = "mapbox://styles/mapbox/outdoors-v11",
                .dark_style = "mapbox://styles/mapbox/outdoors-v11",
                .imagery = false,
                .attribution = detail::mapbox_attribution,
                .logo = detail::mapbox_logo},
    BasemapInfo{.basemap = Basemap::mapbox_satellite,
                .service = BasemapService::mapbox,
                .setting_value = "mapboxSatellite",
                .light_style = "mapbox://styles/mapbox/satellite-v9",
                .dark_style = "mapbox://styles/mapbox/satellite-v9",
                .imagery = true,
                .attribution = detail::mapbox_satellite_attribution,
                .logo = detail::mapbox_logo},
    BasemapInfo{.basemap = Basemap::mapbox_satellite_streets,
                .service = BasemapService::mapbox,
                .setting_value = "mapboxSatelliteStreets",
                .light_style = "mapbox://styles/mapbox/satellite-streets-v11",
                .dark_style = "mapbox://styles/mapbox/satellite-streets-v11",
                .imagery = true,
                .attribution = detail::mapbox_satellite_attribution,
                .logo = detail::mapbox_logo},
};
static_assert(core::indexed_by_enumerator(basemap_table,
                                          &BasemapInfo::basemap) and
              basemap_table.size() == every_basemap.size());

/// The basemap's row.
[[nodiscard]] constexpr const BasemapInfo& info(Basemap basemap) noexcept {
  return basemap_table[static_cast<std::size_t>(basemap)];
}

/// Whether the table's rows change service at this basemap: a picker sets a
/// service's rows apart from the ones before.
[[nodiscard]] constexpr bool starts_service(Basemap basemap) noexcept {
  const auto row = static_cast<std::size_t>(basemap);
  return row == 0 or
         basemap_table[row - 1].service != basemap_table[row].service;
}
static_assert(static_cast<std::size_t>(std::ranges::count_if(every_basemap,
                                                             starts_service)) ==
                  every_basemap_service.size(),
              "each service's basemaps stand together");

/// One row of the pickers of a map style, Settings' and the map's own: what
/// the user chooses among. Two basemaps are one of them when they differ only
/// in the labels over the same ground (decision 162).
struct MapStyle {
  /// What it looks like, not always its service's name for it (decision 149).
  std::string_view name;
  /// What it shows; without labels where it can have them.
  Basemap basemap;
  /// What it shows with labels, which a check box beside the pickers turns on
  /// and off; none where there is nothing to turn.
  std::optional<Basemap> labeled = std::nullopt;

  /// Whether `shown` is this style, with or without labels.
  [[nodiscard]] constexpr bool shows(Basemap shown) const noexcept {
    return shown == basemap or shown == labeled;
  }
};

/// The pickers' rows, in the basemaps' order.
inline constexpr std::array map_styles{
    MapStyle{.name = "Light", .basemap = Basemap::positron},
    MapStyle{.name = "Dark", .basemap = Basemap::dark},
    MapStyle{.name = "Color", .basemap = Basemap::liberty},
    MapStyle{.name = "Mapbox", .basemap = Basemap::mapbox},
    MapStyle{.name = "Mapbox Streets", .basemap = Basemap::mapbox_streets},
    MapStyle{.name = "Mapbox Outdoors", .basemap = Basemap::mapbox_outdoors},
    MapStyle{.name = "Mapbox Satellite",
             .basemap = Basemap::mapbox_satellite,
             .labeled = Basemap::mapbox_satellite_streets},
};
static_assert(std::ranges::all_of(every_basemap,
                                  [](Basemap basemap) {
                                    return std::ranges::count_if(
                                               map_styles,
                                               [basemap](const MapStyle& row) {
                                                 return row.shows(basemap);
                                               }) == 1;
                                  }),
              "each basemap is one row's");

/// The row of map_styles that shows `basemap`.
[[nodiscard]] constexpr std::size_t style_row(Basemap basemap) noexcept {
  return static_cast<std::size_t>(
      std::ranges::find_if(
          map_styles,
          [basemap](const MapStyle& row) { return row.shows(basemap); }) -
      map_styles.begin());
}

/// The one row with labels to turn on and off.
inline constexpr std::size_t satellite_row =
    style_row(Basemap::mapbox_satellite);
static_assert(std::ranges::count_if(map_styles,
                                    [](const MapStyle& row) {
                                      return row.labeled.has_value();
                                    }) == 1 and
              map_styles[satellite_row].labeled.has_value());

/// The user's choice of a map style: one for both themes, or none, the
/// theme's; and whether Satellite has labels, remembered while another style is
/// chosen. On at first: place names help to find a station (decision 162).
class BasemapChoice {
 public:
  constexpr BasemapChoice() noexcept = default;
  /// `basemap`, or none. When it is a Satellite one, it says whether there are
  /// labels, else `satellite_labels` does.
  constexpr explicit BasemapChoice(std::optional<Basemap> basemap,
                                   bool satellite_labels = true) noexcept
      : satellite_labels_{satellite_labels} {
    choose(basemap);
  }

  /// The basemap chosen, with or without its labels; none for the theme's.
  [[nodiscard]] constexpr std::optional<Basemap> basemap() const noexcept {
    return basemap_;
  }
  [[nodiscard]] constexpr bool satellite_labels() const noexcept {
    return satellite_labels_;
  }

  constexpr void choose(std::optional<Basemap> basemap) noexcept {
    basemap_ = basemap;
    if (satellite_chosen()) {
      satellite_labels_ = basemap == satellite.labeled;
    }
  }
  /// A picker's row: Satellite comes with its labels, or without, as it last
  /// had them.
  constexpr void choose(const MapStyle& style) noexcept {
    basemap_ = satellite_labels_ ? style.labeled.value_or(style.basemap)
                                 : style.basemap;
  }
  constexpr void set_satellite_labels(bool on) noexcept {
    satellite_labels_ = on;
    if (satellite_chosen()) {
      choose(satellite);
    }
  }

  friend constexpr bool operator==(const BasemapChoice&,
                                   const BasemapChoice&) = default;

 private:
  static constexpr const MapStyle& satellite = map_styles[satellite_row];

  [[nodiscard]] constexpr bool satellite_chosen() const noexcept {
    return basemap_ and satellite.shows(*basemap_);
  }

  std::optional<Basemap> basemap_;
  bool satellite_labels_ = true;
};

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
    if (not std::ranges::contains(out.list(), style)) {
      out.styles[out.count] = style;
      ++out.count;
    }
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
  const auto list = styles.list();
  return static_cast<std::size_t>(std::ranges::find(list, style) -
                                  list.begin());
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
