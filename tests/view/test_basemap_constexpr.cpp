// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The basemap table and resolve_basemap (mov/view/basemap.hpp).

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <optional>
#include <string_view>

#include "mov/view/basemap.hpp"
#include "mov/view/settings.hpp"

namespace view = mov::view;
using view::Basemap;

TEST_CASE("the basemap follows the theme unless the user picked one",
          "[view][basemap]") {
  // Decision 61: positron when light, dark when dark.
  STATIC_REQUIRE(view::resolve_basemap({.chosen = std::nullopt,
                                        .dark = false,
                                        .access_token_usable = false}) ==
                 Basemap::positron);
  STATIC_REQUIRE(view::resolve_basemap({.chosen = std::nullopt,
                                        .dark = true,
                                        .access_token_usable = false}) ==
                 Basemap::dark);
  // The user's pick holds in both themes.
  STATIC_REQUIRE(view::resolve_basemap({.chosen = Basemap::liberty,
                                        .dark = false,
                                        .access_token_usable = false}) ==
                 Basemap::liberty);
  STATIC_REQUIRE(view::resolve_basemap({.chosen = Basemap::liberty,
                                        .dark = true,
                                        .access_token_usable = false}) ==
                 Basemap::liberty);
  STATIC_REQUIRE(view::resolve_basemap({.chosen = Basemap::dark,
                                        .dark = false,
                                        .access_token_usable = false}) ==
                 Basemap::dark);
  STATIC_REQUIRE(view::resolve_basemap({.chosen = Basemap::positron,
                                        .dark = true,
                                        .access_token_usable = false}) ==
                 Basemap::positron);
}

TEST_CASE("Mapbox is shown only with a usable access token, else the theme's",
          "[view][basemap]") {
  STATIC_REQUIRE(view::resolve_basemap({.chosen = Basemap::mapbox,
                                        .dark = false,
                                        .access_token_usable = true}) ==
                 Basemap::mapbox);
  STATIC_REQUIRE(view::resolve_basemap({.chosen = Basemap::mapbox,
                                        .dark = true,
                                        .access_token_usable = true}) ==
                 Basemap::mapbox);
  STATIC_REQUIRE(view::resolve_basemap({.chosen = Basemap::mapbox,
                                        .dark = false,
                                        .access_token_usable = false}) ==
                 Basemap::positron);
  STATIC_REQUIRE(view::resolve_basemap({.chosen = Basemap::mapbox,
                                        .dark = true,
                                        .access_token_usable = false}) ==
                 Basemap::dark);
  // A keyless basemap ignores the token.
  STATIC_REQUIRE(view::resolve_basemap({.chosen = Basemap::liberty,
                                        .dark = true,
                                        .access_token_usable = true}) ==
                 Basemap::liberty);
  STATIC_REQUIRE(view::resolve_basemap({.chosen = std::nullopt,
                                        .dark = true,
                                        .access_token_usable = true}) ==
                 Basemap::dark);
}

TEST_CASE("each service lists its styles once, in table order",
          "[view][basemap]") {
  constexpr auto openfreemap =
      view::service_styles(view::BasemapService::openfreemap);
  STATIC_REQUIRE(openfreemap.count == 3);
  STATIC_REQUIRE(openfreemap.styles[0] ==
                 "https://tiles.openfreemap.org/styles/positron");
  STATIC_REQUIRE(openfreemap.styles[1] ==
                 "https://tiles.openfreemap.org/styles/dark");
  STATIC_REQUIRE(openfreemap.styles[2] ==
                 "https://tiles.openfreemap.org/styles/liberty");
  constexpr auto mapbox = view::service_styles(view::BasemapService::mapbox);
  // The versions MapLibre Native's Mapbox configuration lists.
  STATIC_REQUIRE(std::ranges::equal(
      mapbox.list(),
      std::array<std::string_view, 6>{
          "mapbox://styles/mapbox/light-v10", "mapbox://styles/mapbox/dark-v10",
          "mapbox://styles/mapbox/streets-v11",
          "mapbox://styles/mapbox/outdoors-v11",
          "mapbox://styles/mapbox/satellite-v9",
          "mapbox://styles/mapbox/satellite-streets-v11"}));
}

TEST_CASE(
    "every Mapbox style needs the token, and \"mapbox\" keeps its meaning",
    "[view][basemap]") {
  constexpr std::array added{Basemap::mapbox_streets, Basemap::mapbox_outdoors,
                             Basemap::mapbox_satellite,
                             Basemap::mapbox_satellite_streets};
  STATIC_REQUIRE(std::ranges::all_of(added, [](Basemap b) {
    return view::info(b).service == view::BasemapService::mapbox and
           view::info(b).logo == view::info(Basemap::mapbox).logo and
           // One look in both themes.
           view::style_of(b, false) == view::style_of(b, true) and
           view::resolve_basemap(
               {.chosen = b, .dark = true, .access_token_usable = true}) ==
               b and
           view::resolve_basemap(
               {.chosen = b, .dark = true, .access_token_usable = false}) ==
               Basemap::dark;
  }));
  STATIC_REQUIRE(view::info(Basemap::mapbox).setting_value == "mapbox");
  STATIC_REQUIRE(view::info(Basemap::mapbox).light_style ==
                 "mapbox://styles/mapbox/light-v10");
}

TEST_CASE("the satellite styles are the imagery", "[view][basemap]") {
  STATIC_REQUIRE(std::ranges::all_of(
      view::basemap_table, [](const view::BasemapInfo& row) {
        return row.imagery == row.light_style.contains("satellite");
      }));
  STATIC_REQUIRE(std::ranges::count_if(view::basemap_table,
                                       &view::BasemapInfo::imagery) == 2);
}

TEST_CASE("a service's basemaps stand together in the picker",
          "[view][basemap]") {
  STATIC_REQUIRE(view::starts_service(Basemap::positron));
  STATIC_REQUIRE(not view::starts_service(Basemap::liberty));
  STATIC_REQUIRE(view::starts_service(Basemap::mapbox));
  STATIC_REQUIRE(not view::starts_service(Basemap::mapbox_satellite));
}

// Decision 162: Mapbox's two satellite styles are one choice, with labels or
// without.
TEST_CASE("the user chooses among the basemaps, the Satellite pair one of them",
          "[view][basemap]") {
  STATIC_REQUIRE(view::map_styles.size() == view::every_basemap.size() - 1);
  STATIC_REQUIRE(view::map_styles[view::satellite_row].name ==
                 "Mapbox Satellite");
  STATIC_REQUIRE(view::map_styles[view::satellite_row].basemap ==
                 Basemap::mapbox_satellite);
  STATIC_REQUIRE(view::map_styles[view::satellite_row].labeled ==
                 Basemap::mapbox_satellite_streets);
  STATIC_REQUIRE(view::style_row(Basemap::mapbox_satellite) ==
                 view::satellite_row);
  STATIC_REQUIRE(view::style_row(Basemap::mapbox_satellite_streets) ==
                 view::satellite_row);
  STATIC_REQUIRE(view::style_row(Basemap::positron) == 0);
  STATIC_REQUIRE(view::style_row(Basemap::mapbox_outdoors) == 5);
  // Each has a name of its own.
  STATIC_REQUIRE(
      std::ranges::all_of(view::map_styles, [](const view::MapStyle& row) {
        return not row.name.empty() and
               std::ranges::count(view::map_styles, row.name,
                                  &view::MapStyle::name) == 1;
      }));
}

namespace {

constexpr const view::MapStyle& satellite =
    view::map_styles[view::satellite_row];

/// The basemap that `choice` is once Satellite is picked in it.
constexpr std::optional<Basemap> satellite_of(view::BasemapChoice choice) {
  choice.choose(satellite);
  return choice.basemap();
}

constexpr view::BasemapChoice with_labels(view::BasemapChoice choice, bool on) {
  choice.set_satellite_labels(on);
  return choice;
}

}  // namespace

TEST_CASE("Satellite's labels are on at first, and remembered",
          "[view][basemap]") {
  using view::BasemapChoice;
  constexpr BasemapChoice first;
  STATIC_REQUIRE(not first.basemap().has_value());
  STATIC_REQUIRE(first.satellite_labels());
  STATIC_REQUIRE(satellite_of(first) == Basemap::mapbox_satellite_streets);

  // Turned off on Satellite: another basemap of the pair.
  constexpr BasemapChoice labeled{Basemap::mapbox_satellite_streets};
  constexpr BasemapChoice bare = with_labels(labeled, false);
  STATIC_REQUIRE(bare.basemap() == Basemap::mapbox_satellite);
  STATIC_REQUIRE(with_labels(bare, true) == labeled);

  // Off, they stay off over another style and back.
  constexpr BasemapChoice over_dark = [](BasemapChoice choice) {
    choice.choose(Basemap::dark);
    return choice;
  }(bare);
  STATIC_REQUIRE(over_dark.basemap() == Basemap::dark);
  STATIC_REQUIRE(not over_dark.satellite_labels());
  STATIC_REQUIRE(satellite_of(over_dark) == Basemap::mapbox_satellite);

  // Turned over another style, they leave it alone.
  STATIC_REQUIRE(with_labels(over_dark, true).basemap() == Basemap::dark);
  STATIC_REQUIRE(with_labels(first, false).basemap() == std::nullopt);
}

TEST_CASE("a Satellite basemap says itself whether it has labels",
          "[view][basemap]") {
  using view::BasemapChoice;
  STATIC_REQUIRE(
      not BasemapChoice{Basemap::mapbox_satellite, true}.satellite_labels());
  STATIC_REQUIRE(BasemapChoice{Basemap::mapbox_satellite_streets, false}
                     .satellite_labels());
  STATIC_REQUIRE(not BasemapChoice{Basemap::dark, false}.satellite_labels());
}

TEST_CASE("a basemap's map type is its style's place in its service's list",
          "[view][basemap]") {
  STATIC_REQUIRE(view::map_type_index(Basemap::positron, false) == 0);
  STATIC_REQUIRE(view::map_type_index(Basemap::positron, true) == 0);
  STATIC_REQUIRE(view::map_type_index(Basemap::dark, false) == 1);
  STATIC_REQUIRE(view::map_type_index(Basemap::liberty, true) == 2);
  // Mapbox follows the theme (decision 61) within its own plugin.
  STATIC_REQUIRE(view::map_type_index(Basemap::mapbox, false) == 0);
  STATIC_REQUIRE(view::map_type_index(Basemap::mapbox, true) == 1);
  STATIC_REQUIRE(std::ranges::all_of(view::every_basemap, [](Basemap b) {
    const auto styles = view::service_styles(view::info(b).service);
    return std::ranges::all_of(std::array{false, true}, [&](bool dark) {
      const std::size_t index = view::map_type_index(b, dark);
      return index < styles.count and
             styles.styles[index] == view::style_of(b, dark);
    });
  }));
}

TEST_CASE(
    "every basemap has a setting value, a style and an attribution with links",
    "[view][basemap]") {
  STATIC_REQUIRE(std::ranges::all_of(
      view::basemap_table, [](const view::BasemapInfo& row) {
        const bool styled = row.light_style.starts_with("https://") or
                            (row.service == view::BasemapService::mapbox and
                             row.light_style.starts_with("mapbox://"));
        return not row.setting_value.empty() and styled and
               not row.dark_style.empty() and not row.attribution.empty() and
               std::ranges::all_of(row.attribution,
                                   [](const view::AttributionLink& link) {
                                     return not link.text.empty() and
                                            link.url.starts_with("https://");
                                   }) and
               std::ranges::count(view::basemap_table, row.setting_value,
                                  &view::BasemapInfo::setting_value) == 1 and
               row.setting_value != "followTheme";
      }));
  STATIC_REQUIRE(view::info(Basemap::dark).setting_value == "dark");
  STATIC_REQUIRE(view::info(Basemap::positron).light_style ==
                 "https://tiles.openfreemap.org/styles/positron");
  STATIC_REQUIRE(not view::info(Basemap::positron).logo.has_value());
}

TEST_CASE("Mapbox's attribution is what its terms require", "[view][basemap]") {
  // Mapbox Product Terms (2026-10-20) 1.4.1, 1.4.2: the logo, "© Mapbox",
  // "© OpenStreetMap" and "Improve this map", each linked as the terms say.
  constexpr const view::BasemapInfo& row = view::info(Basemap::mapbox);
  STATIC_REQUIRE(row.logo ==
                 std::optional{view::BasemapLogo{.file = "mapbox-logo.svg",
                                                 .name = "Mapbox logo"}});
  STATIC_REQUIRE(row.attribution.size() == 3);
  STATIC_REQUIRE(row.attribution[0].text == "© Mapbox");
  STATIC_REQUIRE(row.attribution[0].url == "https://www.mapbox.com/about/maps");
  STATIC_REQUIRE(row.attribution[1].text == "© OpenStreetMap");
  STATIC_REQUIRE(row.attribution[1].url ==
                 "https://www.openstreetmap.org/about");
  STATIC_REQUIRE(row.attribution[2].text == "Improve this map");
  STATIC_REQUIRE(row.attribution[2].url ==
                 "https://www.mapbox.com/map-feedback");
  // Over its satellite imagery, Maxar too
  // (https://docs.mapbox.com/help/getting-started/attribution/).
  STATIC_REQUIRE(std::ranges::all_of(
      view::basemap_table, [](const view::BasemapInfo& map) {
        return map.imagery ==
               std::ranges::any_of(
                   map.attribution, [](const view::AttributionLink& link) {
                     return link.text == "© Maxar" and
                            link.url == "https://www.maxar.com/";
                   });
      }));
  STATIC_REQUIRE(view::info(Basemap::mapbox_satellite).attribution.size() == 4);
  STATIC_REQUIRE(
      view::info(Basemap::mapbox_satellite).attribution.data() ==
      view::info(Basemap::mapbox_satellite_streets).attribution.data());
}

// The table's half of the no-disk-cache condition; the plugin's half is
// tested where the map is made (tests/ui/test_map_layers.cpp).
TEST_CASE("Mapbox needs an access token and keeps no tiles on disk",
          "[view][basemap]") {
  // Product Terms 2.8.1: a device cache of 30 days at most.
  STATIC_REQUIRE(view::info(view::BasemapService::mapbox).needs_access_token);
  STATIC_REQUIRE(not view::info(view::BasemapService::mapbox).disk_cache);
  STATIC_REQUIRE(
      not view::info(view::BasemapService::openfreemap).needs_access_token);
  STATIC_REQUIRE(view::info(view::BasemapService::openfreemap).disk_cache);
}

TEST_CASE("the tile cache range fits the map plugin", "[view][basemap]") {
  using view::TileCacheMiB;
  STATIC_REQUIRE(TileCacheMiB::make(64)->bytes() == 64 * 1024 * 1024);
  STATIC_REQUIRE(TileCacheMiB::make(1024)->bytes() == 1024LL * 1024 * 1024);
  // The top of the range (decision 98): the plugin reads at most 2^31 - 1.
  STATIC_REQUIRE(TileCacheMiB::max == 2047);
  STATIC_REQUIRE(TileCacheMiB::make(TileCacheMiB::max)->bytes() ==
                 2'146'435'072);
  // Nothing outside the range can be made: 2048 MiB would not fit, and a
  // negative size would wrap.
  STATIC_REQUIRE(TileCacheMiB::make(TileCacheMiB::max + 1).error() ==
                 view::ValueFault::out_of_range);
  STATIC_REQUIRE(TileCacheMiB::make(TileCacheMiB::min - 1).error() ==
                 view::ValueFault::out_of_range);
  STATIC_REQUIRE(not TileCacheMiB::make(-1).has_value());
  STATIC_REQUIRE(not TileCacheMiB::make(4096).has_value());
  STATIC_REQUIRE(view::Preferences{}.tile_cache.mib() == 1024);
}
