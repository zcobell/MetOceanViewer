// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/settings.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/core/ascii.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/display.hpp"
#include "mov/view/saved_station.hpp"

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

constexpr SettingKey<std::vector<SavedStation>, SavedStationList> favorites_key{
    .name = "state/favorites", .codec = {.cap = favorites_cap}};
constexpr SettingKey<std::vector<SavedStation>, SavedStationList> recents_key{
    .name = "state/recents", .codec = {.cap = recents_cap}};

}  // namespace

LenientRead<std::vector<SavedStation>> SavedStationList::read(
    std::string_view text) const {
  LenientRead<std::vector<SavedStation>> read;
  for (const auto part : std::views::split(text, ',')) {
    const std::string_view entry = core::ascii::trim(std::string_view{part});
    if (entry.empty()) {
      continue;
    }
    std::optional<SavedStation> station = parse_saved_station(entry);
    if (not station) {
      read.dropped.emplace_back(entry);
    } else if (read.value.size() < cap and
               std::ranges::find(read.value, *station) == read.value.end()) {
      read.value.push_back(*std::move(station));
    }
  }
  return read;
}

std::string SavedStationList::format(
    const std::vector<SavedStation>& stations) const {
  std::string text;
  for (const SavedStation& station :
       stations | std::views::take(static_cast<std::ptrdiff_t>(cap))) {
    text += text.empty() ? "" : ",";
    text += format_saved_station(station);
  }
  return text;
}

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
          .favorites =
              reader.read_each(favorites_key, defaults.remembered.favorites),
          .recents =
              reader.read_each(recents_key, defaults.remembered.recents)}};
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
      favorites_key.entry(settings.remembered.favorites),
      recents_key.entry(settings.remembered.recents),
  };
}

}  // namespace mov::view
