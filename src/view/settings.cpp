// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/settings.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/detail/text.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/camera_position.hpp"
#include "mov/view/display.hpp"

namespace mov::view {

namespace {

// The keys (docs/gui-design.md §4.10).
constexpr Choice theme_tokens{
    std::array{std::pair{ThemePreference::system, std::string_view{"System"}},
               std::pair{ThemePreference::light, std::string_view{"Light"}},
               std::pair{ThemePreference::dark, std::string_view{"Dark"}}}};
constexpr SettingKey<ThemePreference, decltype(theme_tokens)> theme_key{
    .name = "appearance/theme", .codec = theme_tokens};
constexpr SettingKey<bool, Flag> updates_enabled_key{.name = "updates/enabled",
                                                     .codec = {}};
constexpr Choice unit_tokens{std::array{
    std::pair{core::UnitSystem::metric, std::string_view{"metric"}},
    std::pair{core::UnitSystem::english, std::string_view{"english"}}}};
constexpr SettingKey<core::UnitSystem, decltype(unit_tokens)> units_key{
    .name = "defaults/units", .codec = unit_tokens};

/// The display zone: `System`, or a zone id (ZoneId's spelling). Whether
/// the platform knows a well-formed id is the app's question.
struct ZoneCodec {
  [[nodiscard]] static std::expected<DisplayZone, ValueFault> parse(
      std::string_view text) {
    if (text == system_zone_token) {
      return SystemZone{};
    }
    return ZoneId::make(text)
        .transform([](ZoneId id) -> DisplayZone { return id; })
        .transform_error([](ZoneIdError) { return ValueFault::unreadable; });
  }
  [[nodiscard]] static std::string format(const DisplayZone& zone) {
    return std::visit(
        core::Overloaded{
            [](SystemZone) { return std::string{system_zone_token}; },
            [](const ZoneId& id) { return std::string{id.view()}; }},
        zone);
  }
};
constexpr SettingKey<DisplayZone, ZoneCodec> display_zone_key{
    .name = "defaults/displayZone", .codec = {}};
constexpr SettingKey<bool, Flag> first_run_dismissed_key{
    .name = "state/firstRunDismissed", .codec = {}};

/// `map/basemap`: "followTheme", or a basemap's token (basemap_table).
struct BasemapChoice {
  static constexpr std::string_view follow_theme = "followTheme";

  [[nodiscard]] static constexpr std::expected<std::optional<Basemap>,
                                               ValueFault>
  parse(std::string_view text) noexcept {
    if (text == follow_theme) {
      return std::optional<Basemap>{};
    }
    const auto row =
        std::ranges::find(basemap_table, text, &BasemapInfo::token);
    if (row == basemap_table.end()) {
      return std::unexpected{ValueFault::unreadable};
    }
    return std::optional{row->basemap};
  }
  [[nodiscard]] static std::string format(std::optional<Basemap> chosen) {
    return std::string{chosen ? info(*chosen).token : follow_theme};
  }
};
static_assert(SettingCodec<BasemapChoice, std::optional<Basemap>>);
constexpr SettingKey<std::optional<Basemap>, BasemapChoice> basemap_key{
    .name = "map/basemap", .codec = {}};
static_assert(SettingCodec<TileCacheSize, TileCacheMiB>);
constexpr SettingKey<TileCacheMiB, TileCacheSize> tile_cache_key{
    .name = "map/tileCacheMiB", .codec = {}};

/// `state/camera`: "lat,lon,zoom level", each the shortest decimal that
/// reads back as the value (CameraPosition's are rounded, so short).
struct CameraCodec {
  [[nodiscard]] static std::expected<CameraPosition, ValueFault> parse(
      std::string_view text) {
    std::array<double, 3> numbers{};
    for (std::size_t i = 0; i < numbers.size(); ++i) {
      const std::size_t comma = text.find(',');
      const bool last = i + 1 == numbers.size();
      if (last != (comma == std::string_view::npos)) {
        return std::unexpected{ValueFault::unreadable};
      }
      const auto number = io::detail::parse_double(text.substr(0, comma));
      if (not number) {
        return std::unexpected{ValueFault::unreadable};
      }
      numbers[i] = *number;
      text.remove_prefix(last ? text.size() : comma + 1);
    }
    // parse_double gives only finite numbers: any error is a range's.
    return CameraPosition::make({.lat = numbers[0], .lon = numbers[1]},
                                numbers[2])
        .transform_error(
            [](CameraPositionError) { return ValueFault::out_of_range; });
  }
  [[nodiscard]] static std::string format(const CameraPosition& camera) {
    return std::format("{},{},{}", camera.center().lat(), camera.center().lon(),
                       camera.zoom_level());
  }
};
static_assert(SettingCodec<CameraCodec, CameraPosition>);
constexpr SettingKey<CameraPosition, CameraCodec> camera_key{
    .name = "state/camera", .codec = {}};

}  // namespace

ParsedSettings parse_user_settings(const SettingsEntries& entries) {
  SettingsReader reader{entries};
  const UserSettings defaults;
  const UserSettings settings{
      .preferences =
          {.theme = reader.read(theme_key, defaults.preferences.theme),
           .updates_enabled = reader.read(updates_enabled_key,
                                          defaults.preferences.updates_enabled),
           .display = {.units = reader.read(units_key,
                                            defaults.preferences.display.units),
                       .zone = reader.read(display_zone_key,
                                           defaults.preferences.display.zone)},
           .basemap = reader.read(basemap_key, defaults.preferences.basemap),
           .tile_cache =
               reader.read(tile_cache_key, defaults.preferences.tile_cache)},
      .remembered = {
          .first_run_dismissed = reader.read(
              first_run_dismissed_key, defaults.remembered.first_run_dismissed),
          .camera = reader.read(camera_key, defaults.remembered.camera)}};
  return ParsedSettings{.settings = settings,
                        .problems = std::move(reader).problems()};
}

SettingsEntries serialize_user_settings(const UserSettings& settings) {
  return {
      theme_key.entry(settings.preferences.theme),
      updates_enabled_key.entry(settings.preferences.updates_enabled),
      units_key.entry(settings.preferences.display.units),
      display_zone_key.entry(settings.preferences.display.zone),
      basemap_key.entry(settings.preferences.basemap),
      tile_cache_key.entry(settings.preferences.tile_cache),
      first_run_dismissed_key.entry(settings.remembered.first_run_dismissed),
      camera_key.entry(settings.remembered.camera),
  };
}

}  // namespace mov::view
