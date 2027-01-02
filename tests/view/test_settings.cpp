// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The settings file as values (mov/view/settings.hpp; docs/gui-design.md
// §4.10): each codec's round trip and bad values, the reader's defaults and
// problems, and parse_user_settings against serialize_user_settings. The
// sample keys below stand for the ones each work package adds; when a real
// key arrives, its rows join the last cases.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/core/version.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/test/must.hpp"
#include "mov/view/camera_position.hpp"
#include "mov/view/display.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/put_first.hpp"
#include "mov/view/saved_station.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/state_key.hpp"
#include "mov/view/type_states.hpp"

namespace {

using namespace mov::view;
using mov::core::UnitSystem;

CameraPosition camera(double lat, double lon, double zoom) {
  auto made = CameraPosition::make({.lat = lat, .lon = lon}, zoom);
  REQUIRE(made.has_value());
  return *made;
}

ZoneId zone(std::string_view id) {
  auto z = ZoneId::make(id);
  REQUIRE(z.has_value());
  return *std::move(z);
}

enum class Shade : std::uint8_t { system, light, dark };

constexpr Choice shades{
    std::array{std::pair{Shade::system, std::string_view{"System"}},
               std::pair{Shade::light, std::string_view{"Light"}},
               std::pair{Shade::dark, std::string_view{"Dark"}}}};
constexpr IntegerIn<int> cache_mib{.min = 64, .max = 8192};

constexpr SettingKey<Shade, decltype(shades)> shade_key{.name = "look/shade",
                                                        .codec = shades};
constexpr SettingKey<bool, Flag> enabled_key{.name = "updates/enabled",
                                             .codec = {}};
constexpr SettingKey<int, IntegerIn<int>> cache_key{.name = "map/cacheMiB",
                                                    .codec = cache_mib};

/// A schema as the app's will be: defaults in the initializers.
struct Sample {
  Shade shade = Shade::system;
  bool enabled = true;
  int cache = 2048;
  friend bool operator==(const Sample&, const Sample&) = default;
};

struct ParsedSample {
  Sample sample;
  std::vector<SettingProblem> problems;
};

ParsedSample parse_sample(const SettingsEntries& entries) {
  SettingsReader reader{entries};
  const Sample defaults;
  const Sample sample{.shade = reader.read(shade_key, defaults.shade),
                      .enabled = reader.read(enabled_key, defaults.enabled),
                      .cache = reader.read(cache_key, defaults.cache)};
  return {.sample = sample, .problems = std::move(reader).problems()};
}

SettingsEntries serialize_sample(const Sample& s) {
  return {shade_key.entry(s.shade), enabled_key.entry(s.enabled),
          cache_key.entry(s.cache)};
}

SettingProblem rejected(std::string key, std::string value, ValueFault fault) {
  return {.key = std::move(key), .value = std::move(value), .fault = fault};
}

}  // namespace

TEST_CASE("Choice reads each token exactly and writes it back",
          "[view][settings]") {
  CHECK(shades.parse("Dark") == Shade::dark);
  CHECK(shades.parse("System") == Shade::system);
  CHECK(shades.parse("dark") == std::unexpected{ValueFault::unreadable});
  CHECK(shades.parse(" Dark") == std::unexpected{ValueFault::unreadable});
  CHECK(shades.parse("") == std::unexpected{ValueFault::unreadable});
  for (const Shade s : {Shade::system, Shade::light, Shade::dark}) {
    CHECK(shades.parse(shades.format(s)) == s);
  }
}

TEST_CASE("Flag reads true and false only", "[view][settings]") {
  CHECK(Flag::parse("true") == true);
  CHECK(Flag::parse("false") == false);
  CHECK(Flag::parse("1") == std::unexpected{ValueFault::unreadable});
  CHECK(Flag::parse("True") == std::unexpected{ValueFault::unreadable});
  CHECK(Flag::format(true) == "true");
  CHECK(Flag::format(false) == "false");
}

TEST_CASE("IntegerIn reads decimal integers inside its range",
          "[view][settings]") {
  CHECK(cache_mib.parse("64") == 64);
  CHECK(cache_mib.parse("8192") == 8192);
  CHECK(cache_mib.parse("63") == std::unexpected{ValueFault::out_of_range});
  CHECK(cache_mib.parse("8193") == std::unexpected{ValueFault::out_of_range});
  CHECK(cache_mib.parse("-1") == std::unexpected{ValueFault::out_of_range});
  CHECK(cache_mib.parse("99999999999999999999") ==
        std::unexpected{ValueFault::out_of_range});
  CHECK(cache_mib.parse("") == std::unexpected{ValueFault::unreadable});
  CHECK(cache_mib.parse("2 GiB") == std::unexpected{ValueFault::unreadable});
  CHECK(cache_mib.parse("+100") == std::unexpected{ValueFault::unreadable});
  CHECK(cache_mib.parse("0x100") == std::unexpected{ValueFault::unreadable});
  CHECK(cache_mib.parse("100 ") == std::unexpected{ValueFault::unreadable});
  CHECK(cache_mib.parse(cache_mib.format(4096)) == 4096);
  constexpr IntegerIn<std::int64_t> any{
      .min = std::numeric_limits<std::int64_t>::min(),
      .max = std::numeric_limits<std::int64_t>::max()};
  CHECK(any.parse("-9223372036854775808") ==
        std::numeric_limits<std::int64_t>::min());
  CHECK(any.parse("9223372036854775808") ==
        std::unexpected{ValueFault::out_of_range});
}

TEST_CASE("IntegerIn writes a value outside its range as the nearer bound",
          "[view][settings]") {
  CHECK(cache_mib.format(16) == "64");
  CHECK(cache_mib.format(1 << 20) == "8192");
  CHECK(cache_mib.parse(cache_mib.format(-5)) == 64);
}

TEST_CASE("a reader takes the stored values and reports nothing",
          "[view][settings]") {
  const ParsedSample parsed = parse_sample({{"look/shade", "Dark"},
                                            {"updates/enabled", "false"},
                                            {"map/cacheMiB", "512"}});
  CHECK(parsed.sample ==
        Sample{.shade = Shade::dark, .enabled = false, .cache = 512});
  CHECK(parsed.problems.empty());
}

TEST_CASE("a missing key takes its default and is no problem",
          "[view][settings]") {
  const ParsedSample parsed = parse_sample({});
  CHECK(parsed.sample == Sample{});
  CHECK(parsed.problems.empty());
}

TEST_CASE("each bad value takes its key's default and is reported",
          "[view][settings]") {
  const ParsedSample parsed = parse_sample({{"look/shade", "Purple"},
                                            {"updates/enabled", "yes"},
                                            {"map/cacheMiB", "16"},
                                            {"other/key", "kept out"}});
  CHECK(parsed.sample == Sample{});
  CHECK(parsed.problems ==
        std::vector{rejected("look/shade", "Purple", ValueFault::unreadable),
                    rejected("updates/enabled", "yes", ValueFault::unreadable),
                    rejected("map/cacheMiB", "16", ValueFault::out_of_range)});
}

TEST_CASE("one bad value leaves the other keys' values", "[view][settings]") {
  const ParsedSample parsed = parse_sample({{"look/shade", "Light"},
                                            {"updates/enabled", "maybe"},
                                            {"map/cacheMiB", "100"}});
  CHECK(parsed.sample ==
        Sample{.shade = Shade::light, .enabled = true, .cache = 100});
  CHECK(parsed.problems == std::vector{rejected("updates/enabled", "maybe",
                                                ValueFault::unreadable)});
}

TEST_CASE("serialize then parse gives back every value", "[view][settings]") {
  for (const Shade shade : {Shade::system, Shade::light, Shade::dark}) {
    for (const bool enabled : {true, false}) {
      for (const int cache : {64, 2048, 8192}) {
        const Sample sample{.shade = shade, .enabled = enabled, .cache = cache};
        const ParsedSample back = parse_sample(serialize_sample(sample));
        CHECK(back.sample == sample);
        CHECK(back.problems.empty());
      }
    }
  }
}

TEST_CASE("the user's settings round-trip", "[view][settings]") {
  // Each zone kind once, and both unit systems.
  const std::array<DisplayChoice, 5> displays{
      DisplayChoice{.units = UnitSystem::metric, .zone = SystemZone{}},
      DisplayChoice{.units = UnitSystem::english, .zone = zone("UTC")},
      DisplayChoice{.units = UnitSystem::metric,
                    .zone = zone("America/Chicago")},
      DisplayChoice{.units = UnitSystem::english, .zone = zone("Etc/GMT+5")},
      DisplayChoice{.units = UnitSystem::metric, .zone = zone("UTC-05:00")}};
  const std::array<std::optional<Basemap>, 9> basemaps{
      std::nullopt,
      Basemap::positron,
      Basemap::dark,
      Basemap::liberty,
      Basemap::mapbox,
      Basemap::mapbox_streets,
      Basemap::mapbox_outdoors,
      Basemap::mapbox_satellite,
      Basemap::mapbox_satellite_streets};
  for (const ThemePreference theme :
       {ThemePreference::system, ThemePreference::light,
        ThemePreference::dark}) {
    for (const bool updates : {true, false}) {
      for (const std::optional<Basemap> basemap : basemaps) {
        for (const std::int32_t mib :
             {TileCacheMiB::min, std::int32_t{1024}, TileCacheMiB::max}) {
          const auto cache = TileCacheMiB::make(mib);
          REQUIRE(cache.has_value());
          for (const DisplayChoice& display : displays) {
            for (const bool dismissed : {true, false}) {
              const UserSettings settings{
                  .preferences = {.theme = theme,
                                  .reduce_motion = not updates,
                                  .updates_enabled = updates,
                                  .display = display,
                                  .basemap = BasemapChoice{basemap, updates},
                                  .tile_cache = *cache},
                  .remembered = {.first_run_dismissed = dismissed,
                                 .favorites = {},
                                 .recents = {},
                                 .camera = dismissed
                                               ? camera(30.4044, -87.2112, 9.25)
                                               : home_camera()}};
              const ParsedSettings back =
                  parse_user_settings(serialize_user_settings(settings));
              CHECK(back.settings == settings);
              CHECK(back.problems.empty());
            }
          }
        }
      }
    }
  }
}

TEST_CASE("the first-run card's dismissal is remembered under state/",
          "[view][settings]") {
  CHECK_FALSE(UserSettings{}.remembered.first_run_dismissed);
  const UserSettings dismissed{
      .preferences = {},
      .remembered = {
          .first_run_dismissed = true, .favorites = {}, .recents = {}}};
  const SettingsEntries entries = serialize_user_settings(dismissed);
  const auto stored = entries.find("state/firstRunDismissed");
  REQUIRE(stored != entries.end());
  CHECK(stored->second == "true");
  CHECK(parse_user_settings({{"state/firstRunDismissed", "true"}})
            .settings.remembered.first_run_dismissed);
}

TEST_CASE("a bad first-run value shows the card again and is reported",
          "[view][settings]") {
  const ParsedSettings parsed =
      parse_user_settings({{"state/firstRunDismissed", "yes"}});
  CHECK_FALSE(parsed.settings.remembered.first_run_dismissed);
  CHECK(parsed.problems ==
        std::vector{rejected("state/firstRunDismissed", "yes",
                             ValueFault::unreadable)});
}

TEST_CASE("a newer version's key is neither used nor reported",
          "[view][settings]") {
  SettingsEntries newer = serialize_user_settings(UserSettings{});
  newer.emplace("future/feature", "on");
  const ParsedSettings parsed = parse_user_settings(newer);
  CHECK(parsed.settings == UserSettings{});
  CHECK(parsed.problems.empty());
}

TEST_CASE("the user's settings as the file's text", "[view][settings]") {
  CHECK(serialize_user_settings(UserSettings{}) ==
        SettingsEntries{{"appearance/reduceMotion", "false"},
                        {"appearance/theme", "System"},
                        {"defaults/displayZone", "System"},
                        {"defaults/hwmBreaksFeet", ""},
                        {"defaults/hwmBreaksMeters", ""},
                        {"defaults/pairingToleranceMeters", "100"},
                        {"defaults/units", "metric"},
                        {"map/basemap", "followTheme"},
                        {"map/satelliteLabels", "true"},
                        {"map/tileCacheMiB", "1024"},
                        {"state/camera", "34,-83.5,5.1"},
                        {"state/favorites", ""},
                        {"state/firstRunDismissed", "false"},
                        {"state/networkGroups", ""},
                        {"state/networkTypes", ""},
                        {"state/recentSessions", ""},
                        {"state/recents", ""},
                        {"state/sidePanelOpen", "false"},
                        {"state/updates/checked", ""},
                        {"state/updates/etag", ""},
                        {"state/updates/latest", ""},
                        {"state/updates/url", ""},
                        {"updates/enabled", "true"}});
  CHECK(parse_user_settings({{"defaults/units", "english"}})
            .settings.preferences.display.units == UnitSystem::english);
  CHECK(parse_user_settings({{"defaults/displayZone", "America/Chicago"}})
            .settings.preferences.display.zone ==
        DisplayZone{zone("America/Chicago")});
  CHECK(parse_user_settings({{"updates/enabled", "false"}})
            .settings.preferences.updates_enabled == false);
  CHECK(parse_user_settings({{"appearance/theme", "Light"}})
            .settings.preferences.theme == ThemePreference::light);
  CHECK(parse_user_settings({{"appearance/theme", "Dark"}})
            .settings.preferences.theme == ThemePreference::dark);
}

TEST_CASE("a first run takes every default, with no problem",
          "[view][settings]") {
  const ParsedSettings first = parse_user_settings({});
  CHECK(first.settings == UserSettings{});
  CHECK(first.settings.preferences.updates_enabled);  // decision 76
  // Things move until the user says otherwise (decision 147).
  CHECK_FALSE(first.settings.preferences.reduce_motion);
  // The system's scheme until the user chooses (decision 49).
  CHECK(first.settings.preferences.theme == ThemePreference::system);
  // Metric, in the system's zone (docs/gui-design.md §4.10).
  CHECK(first.settings.preferences.display.units == UnitSystem::metric);
  CHECK(first.settings.preferences.display.zone == DisplayZone{SystemZone{}});
  // The basemap follows the theme (decision 61); a 1 GiB tile cache
  // (decision 98).
  CHECK(first.settings.preferences.basemap.basemap() == std::nullopt);
  // Satellite has labels until they are turned off (decision 162).
  CHECK(first.settings.preferences.basemap.satellite_labels());
  CHECK(first.settings.preferences.tile_cache.mib() == 1024);
  CHECK(first.problems.empty());
}

TEST_CASE("a rejected value of the user's takes its default",
          "[view][settings]") {
  const ParsedSettings bad = parse_user_settings({{"updates/enabled", "no"}});
  CHECK(bad.settings == UserSettings{});
  CHECK(bad.problems ==
        std::vector{rejected("updates/enabled", "no", ValueFault::unreadable)});
}

TEST_CASE("a theme that is not a token takes the system's",
          "[view][settings]") {
  // Tokens are exact: case included.
  for (const char* const value : {"dark", "DARK", "", "Auto"}) {
    INFO(value);
    const ParsedSettings bad =
        parse_user_settings({{"appearance/theme", value}});
    CHECK(bad.settings.preferences.theme == ThemePreference::system);
    CHECK(bad.problems == std::vector{rejected("appearance/theme", value,
                                               ValueFault::unreadable)});
  }
}

TEST_CASE("units that are not a token take metric", "[view][settings]") {
  for (const char* const value : {"Metric", "imperial", "", "english "}) {
    INFO(value);
    const ParsedSettings bad = parse_user_settings({{"defaults/units", value}});
    CHECK(bad.settings.preferences.display.units == UnitSystem::metric);
    CHECK(bad.problems == std::vector{rejected("defaults/units", value,
                                               ValueFault::unreadable)});
  }
}

TEST_CASE("a display zone that is not a zone id takes the system's",
          "[view][settings]") {
  // "system" is not the token, and not refused as an id either: it reads
  // as a zone the app then fails to find (it falls back to the system's).
  CHECK(parse_user_settings({{"defaults/displayZone", "system"}})
            .settings.preferences.display.zone == DisplayZone{zone("system")});
  for (const char* const value :
       {"", "America/Chicago ", "/UTC", "America//Chicago", "Europe/Zürich",
        "UTC\n"}) {
    INFO(value);
    const ParsedSettings bad =
        parse_user_settings({{"defaults/displayZone", value}});
    CHECK(bad.settings.preferences.display.zone == DisplayZone{SystemZone{}});
    CHECK(bad.problems == std::vector{rejected("defaults/displayZone", value,
                                               ValueFault::unreadable)});
  }
}

TEST_CASE("the basemap is a basemap's token, or followTheme",
          "[view][settings]") {
  for (const BasemapInfo& row : basemap_table) {
    INFO(row.setting_value);
    const ParsedSettings read =
        parse_user_settings({{"map/basemap", std::string{row.setting_value}}});
    CHECK(read.settings.preferences.basemap.basemap() == row.basemap);
    CHECK(read.problems.empty());
  }
  CHECK(parse_user_settings({{"map/basemap", "followTheme"}})
            .settings.preferences.basemap.basemap() == std::nullopt);
  for (const char* const value : {"Positron", "osm", "", "follow theme"}) {
    INFO(value);
    const ParsedSettings bad = parse_user_settings({{"map/basemap", value}});
    CHECK(bad.settings.preferences.basemap.basemap() == std::nullopt);
    CHECK(bad.problems ==
          std::vector{rejected("map/basemap", value, ValueFault::unreadable)});
  }
}

// Decision 162: a file from before the check box keeps its map.
TEST_CASE("a Satellite basemap is read with or without its labels",
          "[view][settings]") {
  const auto read = [](const SettingsEntries& entries) {
    const ParsedSettings parsed = parse_user_settings(entries);
    CHECK(parsed.problems.empty());
    return parsed.settings.preferences.basemap;
  };
  CHECK(read({{"map/basemap", "mapboxSatellite"}}) ==
        BasemapChoice{Basemap::mapbox_satellite, false});
  CHECK(read({{"map/basemap", "mapboxSatelliteStreets"}}) ==
        BasemapChoice{Basemap::mapbox_satellite_streets, true});
  // Of two that disagree, in a file edited by hand, the basemap holds.
  CHECK_FALSE(read({{"map/basemap", "mapboxSatellite"},
                    {"map/satelliteLabels", "true"}})
                  .satellite_labels());
  // Remembered while another style is shown.
  CHECK_FALSE(
      read({{"map/basemap", "mapbox"}, {"map/satelliteLabels", "false"}})
          .satellite_labels());
  CHECK(read({{"map/basemap", "mapbox"}}).satellite_labels());

  const ParsedSettings bad =
      parse_user_settings({{"map/satelliteLabels", "off"}});
  CHECK(bad.settings.preferences.basemap.satellite_labels());
  CHECK(bad.problems == std::vector{rejected("map/satelliteLabels", "off",
                                             ValueFault::unreadable)});
}

TEST_CASE("a gauge is looked for within 1 m to 10 km of a run's station",
          "[view][settings]") {
  constexpr const char* key = "defaults/pairingToleranceMeters";
  const auto read = [key](const char* value) {
    return parse_user_settings({{key, value}});
  };
  CHECK(UserSettings{}.preferences.pairing_tolerance.length() ==
        mov::view::default_pairing_tolerance);
  for (const std::int32_t meters : {1, 250, 10'000}) {
    const auto tolerance = mov::view::PairingTolerance::make(meters);
    UserSettings settings;
    settings.preferences.pairing_tolerance = mov::test::must(tolerance);
    CHECK(parse_user_settings(serialize_user_settings(settings)).settings ==
          settings);
  }
  for (const char* value : {"0", "10001", "-5"}) {
    CHECK(read(value).settings == UserSettings{});
    CHECK(read(value).problems ==
          std::vector{rejected(key, value, ValueFault::out_of_range)});
  }
  CHECK(read("100 m").problems ==
        std::vector{rejected(key, "100 m", ValueFault::unreadable)});
}

TEST_CASE("the tile cache is 64 to 2047 MiB", "[view][settings]") {
  // Decision 98: what the map plugin can take, no more.
  CHECK(parse_user_settings({{"map/tileCacheMiB", "64"}})
            .settings.preferences.tile_cache.mib() == 64);
  CHECK(parse_user_settings({{"map/tileCacheMiB", "2047"}})
            .settings.preferences.tile_cache.mib() == 2047);
  for (const char* value : {"63", "2048", "8192", "-1", "4096"}) {
    const ParsedSettings out =
        parse_user_settings({{"map/tileCacheMiB", value}});
    CHECK(out.settings.preferences.tile_cache.mib() == 1024);
    CHECK(out.problems == std::vector{rejected("map/tileCacheMiB", value,
                                               ValueFault::out_of_range)});
  }
  const ParsedSettings text =
      parse_user_settings({{"map/tileCacheMiB", "2 GiB"}});
  CHECK(text.settings.preferences.tile_cache.mib() == 1024);
  CHECK(text.problems == std::vector{rejected("map/tileCacheMiB", "2 GiB",
                                              ValueFault::unreadable)});
}

TEST_CASE("the camera is remembered as lat,lon,zoom level",
          "[view][settings]") {
  // The home view at first (docs/gui-design.md §4.10).
  CHECK(UserSettings{}.remembered.camera == home_camera());
  // Every position round-trips through its shortest text.
  for (const CameraPosition& where :
       {camera(30.4044, -87.2112, 9.25), camera(-90, 180, 0),
        camera(90, -179.999999, CameraPosition::max_zoom_level),
        camera(0.000001, 0.000001, 0.0001),
        camera(12.3456789, 98.7654321, 3.33333)}) {
    const UserSettings settings{.preferences = {},
                                .remembered = {.camera = where}};
    const ParsedSettings back =
        parse_user_settings(serialize_user_settings(settings));
    CHECK(back.settings.remembered.camera == where);
    CHECK(back.problems.empty());
  }
  CHECK(serialize_user_settings(
            {.preferences = {},
             .remembered = {.camera = camera(30.4044, -87.2112, 9.25)}})
            .at("state/camera") == "30.4044,-87.2112,9.25");
  // Read with the map's precision.
  CHECK(parse_user_settings({{"state/camera", "29.5,-90.25,11"}})
            .settings.remembered.camera == camera(29.5, -90.25, 11));
  CHECK(parse_user_settings({{"state/camera", "1e1,+20,3.0"}})
            .settings.remembered.camera == camera(10, 20, 3));
}

TEST_CASE("a camera that is not lat,lon,zoom level takes the home view",
          "[view][settings]") {
  for (const char* const value :
       {"", "34,-83.5", "34,-83.5,5.1,2", "34;-83.5;5.1", "34, -83.5, 5.1",
        "34,-83.5,", ",-83.5,5.1", "nan,0,5", "34,inf,5", "north,west,5",
        "34,-83.5,5.1x"}) {
    INFO(value);
    const ParsedSettings bad = parse_user_settings({{"state/camera", value}});
    CHECK(bad.settings.remembered.camera == home_camera());
    CHECK(bad.problems ==
          std::vector{rejected("state/camera", value, ValueFault::unreadable)});
  }
  for (const char* const value :
       {"91,0,5", "0,-181,5", "0,361,5", "0,0,-1", "0,0,24.5", "1e400,0,5"}) {
    INFO(value);
    const ParsedSettings bad = parse_user_settings({{"state/camera", value}});
    CHECK(bad.settings.remembered.camera == home_camera());
    const auto fault = std::string_view{value} == "1e400,0,5"
                           ? ValueFault::unreadable
                           : ValueFault::out_of_range;
    CHECK(bad.problems == std::vector{rejected("state/camera", value, fault)});
  }
}

namespace {

SavedStation saved(std::string_view text) {
  return mov::test::must(parse_saved_station(text));
}

/// `n` distinct CO-OPS stations, 1000000 upwards.
std::vector<SavedStation> coops_stations(std::size_t n) {
  std::vector<SavedStation> out;
  out.reserve(n);
  for (std::size_t i = 0; i < n; ++i) {
    out.push_back(saved("noaa_coops:" + std::to_string(1'000'000 + i)));
  }
  return out;
}

mov::fetch::EntityTag etag(std::string_view text) {
  return mov::test::must(mov::fetch::EntityTag::make(text));
}

constexpr std::string_view release_url =
    "https://github.com/zcobell/MetOceanViewer/releases/tag/v5.1.0";

UserSettings with_record(std::optional<UpdateRecord> record) {
  UserSettings settings;
  settings.remembered.last_update_check = std::move(record);
  return settings;
}

}  // namespace

TEST_CASE("favorites and recents round-trip in their order",
          "[view][settings][favorites]") {
  const std::vector<SavedStation> favorites{saved("usgs:USGS-01646500"),
                                            saved("noaa_coops:8761724"),
                                            saved("ndbc:42001")};
  const std::vector<SavedStation> recents{saved("ndbc:BURL1"),
                                          saved("noaa_coops:8735180")};
  UserSettings settings;
  settings.remembered.favorites = favorites;
  settings.remembered.recents = recents;
  const SettingsEntries entries = serialize_user_settings(settings);
  CHECK(entries.at("state/favorites") ==
        "usgs:USGS-01646500,noaa_coops:8761724,ndbc:42001");
  CHECK(entries.at("state/recents") == "ndbc:BURL1,noaa_coops:8735180");
  const ParsedSettings back = parse_user_settings(entries);
  CHECK(back.settings == settings);
  CHECK(back.problems.empty());
}

TEST_CASE("a favorite that does not parse is dropped with one problem",
          "[view][settings][favorites]") {
  // Two bad entries among good ones: the good ones stay, in order, and one
  // problem names both bad ones.
  const ParsedSettings parsed =
      parse_user_settings({{"state/favorites",
                            "noaa_coops:8761724,harmonics:x,ndbc:42001, "
                            ",coops:123,usgs:01646500"}});
  CHECK(parsed.settings.remembered.favorites ==
        std::vector{saved("noaa_coops:8761724"), saved("ndbc:42001")});
  CHECK(parsed.problems ==
        std::vector{rejected("state/favorites",
                             "harmonics:x,coops:123,usgs:01646500",
                             ValueFault::unreadable)});
}

TEST_CASE("a recent that does not parse is dropped with one problem",
          "[view][settings][recents]") {
  const ParsedSettings parsed =
      parse_user_settings({{"state/recents", "ndbc:42001,8761724"}});
  CHECK(parsed.settings.remembered.recents == std::vector{saved("ndbc:42001")});
  CHECK(parsed.problems == std::vector{rejected("state/recents", "8761724",
                                                ValueFault::unreadable)});
}

/// Whether SettingsReader::read takes a key of type `Key`.
template <class Key, class T>
concept strictly_readable =
    requires(SettingsReader& reader, const Key& key, T fallback) {
      reader.read(key, std::move(fallback));
    };

TEST_CASE("a lenient key is read only by read_each", "[view][settings]") {
  // read() would drop the report of the entries the codec left out.
  STATIC_REQUIRE_FALSE(
      strictly_readable<SettingKey<std::vector<SavedStation>, SavedStationList>,
                        std::vector<SavedStation>>);
  STATIC_REQUIRE(strictly_readable<SettingKey<bool, Flag>, bool>);
}

TEST_CASE("favorites are capped at 500 and recents at 10",
          "[view][settings][favorites][recents]") {
  STATIC_REQUIRE(favorites_cap == 500);
  STATIC_REQUIRE(recents_cap == 10);
  const std::vector<SavedStation> many = coops_stations(favorites_cap + 3);
  UserSettings settings;
  settings.remembered.favorites = many;
  settings.remembered.recents = many;
  // Written: the first of each, up to the cap.
  const ParsedSettings back =
      parse_user_settings(serialize_user_settings(settings));
  CHECK(back.settings.remembered.favorites ==
        std::vector(many.begin(), many.begin() + favorites_cap));
  CHECK(back.settings.remembered.recents ==
        std::vector(many.begin(), many.begin() + recents_cap));
  // Read: a longer list keeps its first entries, with no problem.
  std::string text;
  for (const SavedStation& station : many) {
    text += text.empty() ? "" : ",";
    text += format_saved_station(station);
  }
  const ParsedSettings read =
      parse_user_settings({{"state/favorites", text}, {"state/recents", text}});
  CHECK(read.settings.remembered.favorites.size() == favorites_cap);
  CHECK(read.settings.remembered.recents ==
        std::vector(many.begin(), many.begin() + recents_cap));
  CHECK(read.problems.empty());
}

TEST_CASE("a repeated favorite is kept once, where it first stands",
          "[view][settings][favorites]") {
  const ParsedSettings parsed = parse_user_settings(
      {{"state/favorites", "ndbc:42001,noaa_coops:8761724,ndbc:42001"}});
  CHECK(parsed.settings.remembered.favorites ==
        std::vector{saved("ndbc:42001"), saved("noaa_coops:8761724")});
  CHECK(parsed.problems.empty());
}

TEST_CASE("the update check's record round-trips under state/updates/",
          "[view][settings]") {
  using std::chrono::milliseconds;
  const mov::core::Time checked{milliseconds{1'797'000'000'123}};
  const KnownRelease release{
      .version = {.major_version = 5, .minor_version = 1, .patch_version = 0},
      .url = std::string{release_url}};
  const std::array<std::optional<UpdateRecord>, 4> records{
      std::nullopt,
      UpdateRecord{
          .checked = checked, .etag = etag("W/\"abc\""), .latest = release},
      UpdateRecord{.checked = checked, .etag = std::nullopt, .latest = release},
      // A time alone. An ETag without its release does not round-trip: it
      // is dropped (the bad-record case).
      UpdateRecord{
          .checked = checked, .etag = std::nullopt, .latest = std::nullopt}};
  for (const auto& record : records) {
    const UserSettings settings = with_record(record);
    const ParsedSettings back =
        parse_user_settings(serialize_user_settings(settings));
    CHECK(back.settings == settings);
    CHECK(back.problems.empty());
  }
  const SettingsEntries entries =
      serialize_user_settings(with_record(records[1]));
  CHECK(entries.at("state/updates/checked") == "2026-12-11T14:40:00.123Z");
  CHECK(entries.at("state/updates/etag") == "W/\"abc\"");
  CHECK(entries.at("state/updates/latest") == "5.1.0");
  CHECK(entries.at("state/updates/url") == release_url);
}

TEST_CASE("the update check's record keeps a pre-release", "[view][settings]") {
  const UserSettings settings = with_record(UpdateRecord{
      .checked = mov::core::Time{std::chrono::milliseconds{0}},
      .etag = std::nullopt,
      .latest = KnownRelease{
          .version = mov::test::must(mov::core::parse_version("5.0.0-beta.1")),
          .url = std::string{release_url}}});
  const SettingsEntries entries = serialize_user_settings(settings);
  CHECK(entries.at("state/updates/latest") == "5.0.0-beta.1");
  CHECK(parse_user_settings(entries).settings == settings);
}

TEST_CASE("a bad update record value is reported and dropped",
          "[view][settings]") {
  // Not the project's release page: never opened.
  const ParsedSettings elsewhere = parse_user_settings(
      {{"state/updates/checked", "2026-12-10T04:00:00Z"},
       {"state/updates/latest", "5.1.0"},
       {"state/updates/url", "https://example.com/releases/v5.1.0"}});
  CHECK_FALSE(
      mov::test::must(elsewhere.settings.remembered.last_update_check).latest);
  CHECK(elsewhere.problems ==
        std::vector{rejected("state/updates/url",
                             "https://example.com/releases/v5.1.0",
                             ValueFault::unreadable)});
  // No time: no record at all, the next start checks again.
  const ParsedSettings no_time = parse_user_settings(
      {{"state/updates/checked", "yesterday"}, {"state/updates/latest", "5"}});
  CHECK_FALSE(no_time.settings.remembered.last_update_check);
  CHECK(no_time.problems ==
        std::vector{
            rejected("state/updates/checked", "yesterday",
                     ValueFault::unreadable),
            rejected("state/updates/latest", "5", ValueFault::unreadable)});
  const ParsedSettings bad_tag =
      parse_user_settings({{"state/updates/checked", "2026-12-10T04:00:00Z"},
                           {"state/updates/etag", "has space"}});
  CHECK_FALSE(
      mov::test::must(bad_tag.settings.remembered.last_update_check).etag);
  CHECK(bad_tag.problems ==
        std::vector{rejected("state/updates/etag", "has space",
                             ValueFault::unreadable)});
  // An ETag whose release did not read is dropped with it: sent alone, a
  // 304 would confirm a release the record does not hold.
  const ParsedSettings orphan_tag = parse_user_settings(
      {{"state/updates/checked", "2026-12-10T04:00:00Z"},
       {"state/updates/etag", "W/\"abc\""},
       {"state/updates/latest", "5.1.0"},
       {"state/updates/url", "https://example.com/releases/v5.1.0"}});
  const auto orphan =
      mov::test::must(orphan_tag.settings.remembered.last_update_check);
  CHECK_FALSE(orphan.etag);
  CHECK_FALSE(orphan.latest);
}

TEST_CASE("the side panel's open state is remembered, closed at first",
          "[view][settings]") {
  CHECK_FALSE(UserSettings{}.remembered.side_panel_open);
  UserSettings open;
  open.remembered.side_panel_open = true;
  const SettingsEntries entries = serialize_user_settings(open);
  CHECK(entries.at("state/sidePanelOpen") == "true");
  CHECK(parse_user_settings(entries).settings == open);
  const ParsedSettings bad =
      parse_user_settings({{"state/sidePanelOpen", "1"}});
  CHECK_FALSE(bad.settings.remembered.side_panel_open);
  CHECK(bad.problems == std::vector{rejected("state/sidePanelOpen", "1",
                                             ValueFault::unreadable)});
}

TEST_CASE("the Data panel's open groups are remembered, each by its key",
          "[view][settings]") {
  CHECK(UserSettings{}.remembered.network_groups.empty());
  UserSettings some;
  some.remembered.network_groups = {{"region:north_america", true},
                                    {"region:international", false},
                                    {"network:ndbc", false}};
  const SettingsEntries entries = serialize_user_settings(some);
  CHECK(entries.at("state/networkGroups") ==
        "-network:ndbc,-region:international,+region:north_america");
  const ParsedSettings back = parse_user_settings(entries);
  CHECK(back.settings == some);
  CHECK(back.problems.empty());
  // Spaces and empty entries are no problem; a key given twice keeps its
  // last state.
  CHECK(parse_user_settings(
            {{"state/networkGroups", " +network:usgs, ,-network:usgs"}})
            .settings.remembered.network_groups ==
        GroupStates{{"network:usgs", false}});

  SECTION("an entry that is no sign and group key is dropped, the rest kept") {
    const ParsedSettings bad =
        parse_user_settings({{"state/networkGroups",
                              "+region:north_america,region:europe,+region:eu "
                              "rope,-network:,*network:ndbc,+"}});
    CHECK(bad.settings.remembered.network_groups ==
          GroupStates{{"region:north_america", true}});
    CHECK(
        bad.problems ==
        std::vector{rejected("state/networkGroups",
                             "region:europe,+region:eu rope,-network:,*network:"
                             "ndbc,+",
                             ValueFault::unreadable)});
  }
}

TEST_CASE("a later version's kind of group is kept, quietly",
          "[view][settings]") {
  const SettingsEntries later{
      {"state/networkGroups",
       "+region:europe,-basin:north-sea,+network:uk-ea"}};
  const ParsedSettings read = parse_user_settings(later);
  CHECK(read.problems.empty());
  CHECK(serialize_user_settings(read.settings).at("state/networkGroups") ==
        "-basin:north-sea,+network:uk-ea,+region:europe");
}

TEST_CASE("the station types' switches are remembered, each by its token",
          "[view][settings]") {
  CHECK(UserSettings{}.remembered.network_types.empty());
  UserSettings some;
  some.remembered.network_types = {
      {"ndbc.buoy", false}, {"uk-ea.tide", false}, {"usgs.stream", true}};
  const SettingsEntries entries = serialize_user_settings(some);
  CHECK(entries.at("state/networkTypes") ==
        "-ndbc.buoy,-uk-ea.tide,+usgs.stream");
  const ParsedSettings back = parse_user_settings(entries);
  CHECK(back.settings == some);
  CHECK(back.problems.empty());

  SECTION("a corrupt entry is dropped and reported, the rest kept") {
    const ParsedSettings bad = parse_user_settings(
        {{"state/networkTypes", "+usgs.stream,ndbc.buoy,-buoy,+,-a.b c"}});
    CHECK(bad.settings.remembered.network_types ==
          mov::view::TypeStates{{"usgs.stream", true}});
    CHECK(bad.problems ==
          std::vector{rejected("state/networkTypes", "ndbc.buoy,-buoy,+,-a.b c",
                               ValueFault::unreadable)});
  }

  SECTION("a list past the cap keeps its first keys and says so") {
    std::string text;
    for (std::size_t i = 0; i <= mov::view::max_state_keys; ++i) {
      text += (i == 0 ? "+n.t" : ",+n.t") + std::to_string(i);
    }
    const ParsedSettings huge =
        parse_user_settings({{"state/networkTypes", text + ",-n.t0"}});
    CHECK(huge.settings.remembered.network_types.size() ==
          mov::view::max_state_keys);
    // A key it has may still change.
    CHECK_FALSE(huge.settings.remembered.network_types.at("n.t0"));
    CHECK(huge.problems ==
          std::vector{rejected("state/networkTypes", "+n.t1000",
                               ValueFault::unreadable)});
  }
}

TEST_CASE("G12's Clear mark is a retired key: ignored, never written",
          "[view][settings][migration]") {
  CHECK(std::ranges::contains(retired_setting_keys,
                              std::string_view{"state/tileCacheClearPending"}));
  for (const std::string_view value : {"true", "false", "1"}) {
    const ParsedSettings parsed = parse_user_settings(
        {{"state/tileCacheClearPending", std::string{value}}});
    CHECK(parsed.settings == UserSettings{});
    CHECK(parsed.problems.empty());
  }
  for (const std::string_view key : retired_setting_keys) {
    CHECK_FALSE(serialize_user_settings({}).contains(std::string{key}));
  }
}

TEST_CASE("the tile cache picker lists the presets and the size in use",
          "[view][settings]") {
  const auto mibs = [](const std::vector<TileCacheMiB>& menu) {
    std::vector<std::int32_t> out(menu.size());
    std::ranges::transform(menu, out.begin(), &TileCacheMiB::mib);
    return out;
  };
  const std::vector<std::int32_t> presets{tile_cache_presets_mib.begin(),
                                          tile_cache_presets_mib.end()};
  CHECK(mibs(tile_cache_menu(*TileCacheMiB::make(1024))) == presets);
  CHECK(mibs(tile_cache_menu(*TileCacheMiB::make(64))) == presets);
  CHECK(mibs(tile_cache_menu(*TileCacheMiB::make(2047))) == presets);
  CHECK(mibs(tile_cache_menu(*TileCacheMiB::make(100))) ==
        std::vector<std::int32_t>{64, 100, 256, 512, 1024, 1536, 2047});
  CHECK(mibs(tile_cache_menu(*TileCacheMiB::make(2000))) ==
        std::vector<std::int32_t>{64, 256, 512, 1024, 1536, 2000, 2047});
}

TEST_CASE("the breaks of new layers of marks are remembered for each unit",
          "[view][settings][marks]") {
  using mov::core::ErrorClasses;
  using mov::core::Length;
  using mov::core::LengthUnit;
  using mov::core::MarkUnit;
  constexpr std::array<double, 7> numbers{-4, -2.25, -1, 0, 1, 2.1, 4};
  ErrorClasses::Breaks breaks{};
  std::ranges::transform(numbers, breaks.begin(), [](double v) {
    return Length::in(v, LengthUnit::foot);
  });
  const ErrorClasses classes = ErrorClasses::make(breaks).value();
  UserSettings settings;
  settings.preferences.hwm_classes.set(MarkUnit::foot, classes);
  CHECK(settings.preferences.hwm_classes.for_unit(MarkUnit::foot) == classes);
  CHECK(settings.preferences.hwm_classes.for_unit(MarkUnit::meter) ==
        ErrorClasses::meters_default());
  const SettingsEntries entries = serialize_user_settings(settings);
  CHECK(entries.at("defaults/hwmBreaksFeet") == "-4,-2.25,-1,0,1,2.1,4");
  CHECK(entries.at("defaults/hwmBreaksMeters").empty());
  CHECK(parse_user_settings(entries).settings == settings);

  // ErrorClasses' own are no choice of the user's.
  settings.preferences.hwm_classes.set(MarkUnit::foot,
                                       ErrorClasses::feet_default());
  CHECK(settings == UserSettings{});
}

TEST_CASE("breaks that are no seven rising numbers take the default",
          "[view][settings][marks]") {
  constexpr const char* key = "defaults/hwmBreaksMeters";
  for (const auto& [value, fault] :
       {std::pair{"1,2,3", ValueFault::unreadable},
        std::pair{"1,2,3,4,5,6,7,8", ValueFault::unreadable},
        std::pair{"1,2,3,4,5,6,x", ValueFault::unreadable},
        std::pair{"1,2,3,4,5,6,nan", ValueFault::unreadable},
        std::pair{"1,2,3,4,5,6,6", ValueFault::out_of_range},
        std::pair{"1,2,3,5,4,6,7", ValueFault::out_of_range},
        std::pair{"1,2,3,4,5,6,10001", ValueFault::out_of_range}}) {
    INFO(value);
    const ParsedSettings bad = parse_user_settings({{key, value}});
    CHECK(bad.settings == UserSettings{});
    CHECK(bad.problems == std::vector{rejected(key, value, fault)});
  }
}

namespace {

/// A path that is absolute on every system.
std::filesystem::path at_root(const std::filesystem::path& path) {
  return std::filesystem::current_path().root_path() / path;
}

}  // namespace

TEST_CASE("the recent sessions round-trip in their order",
          "[view][settings][recent_sessions]") {
  // What separates two of them, what escapes that, a line end, a space at the
  // end, and letters that are no ASCII.
  const std::vector<std::filesystem::path> files{
      at_root("data/ivan.movs"), at_root("data/a, b/50%2C.movs"),
      at_root("data/two\nlines .movs "),
      at_root(std::filesystem::path{u8"data/Übung/波.movs"})};
  UserSettings settings;
  settings.remembered.recent_sessions = files;
  const SettingsEntries entries = serialize_user_settings(settings);
  const std::string& text = entries.at("state/recentSessions");
  CHECK(std::ranges::count(text, ',') == 3);
  CHECK(std::ranges::all_of(text, [](char c) { return c > ' ' and c <= '~'; }));
  const ParsedSettings back = parse_user_settings(entries);
  CHECK(back.settings == settings);
  CHECK(back.problems.empty());
}

// The name of a file is bytes there, of any kind.
TEST_CASE("a recent session's name need be no text",
          "[view][settings][recent_sessions]") {
  if constexpr (std::filesystem::path::preferred_separator != '/') {
    SKIP("a file's name is text on this system");
  }
  const std::filesystem::path file{std::string{"/data/\xff\xfe.movs"}};
  const RecentFileList list{.cap = 1};
  CHECK(list.format({file}) == "/data/%FF%FE.movs");
  CHECK(list.read("/data/%FF%fe.movs").value == std::vector{file});
}

TEST_CASE("a recent session that is no path of a file is dropped",
          "[view][settings][recent_sessions]") {
  const RecentFileList list{.cap = 9};
  const std::filesystem::path good = at_root("a.movs");
  const std::string text = list.format({good});
  // From wherever the application happened to run; an escape that is none, cut
  // short, or of the byte that ends a name.
  const auto read = list.read(text + ",b.movs,,/%G0, /%2,/%,/a%00b");
  CHECK(read.value == std::vector{good});
  CHECK(read.dropped ==
        std::vector<std::string>{"b.movs", "/%G0", "/%2", "/%", "/a%00b"});
}

TEST_CASE("ten recent sessions are kept, each once",
          "[view][settings][recent_sessions]") {
  STATIC_REQUIRE(recent_sessions_cap == 10);
  std::vector<std::filesystem::path> files;
  std::ranges::transform(
      std::views::iota(0, 13), std::back_inserter(files),
      [](int i) { return at_root(std::to_string(i) + ".movs"); });
  UserSettings settings;
  settings.remembered.recent_sessions = files;
  CHECK(parse_user_settings(serialize_user_settings(settings))
            .settings.remembered.recent_sessions ==
        std::vector(files.begin(), files.begin() + 10));

  const RecentFileList all{.cap = 20};
  files.push_back(files.front());
  CHECK(all.read(all.format(files)).value ==
        std::vector(files.begin(), files.end() - 1));

  std::vector<std::filesystem::path> last;
  std::ranges::for_each(files, [&last](const auto& file) {
    mov::view::put_first(last, file, 3);
  });
  CHECK(last == std::vector{files[0], files[12], files[11]});
  mov::view::put_first(last, files[11], 3);
  CHECK(last == std::vector{files[11], files[0], files[12]});
}
