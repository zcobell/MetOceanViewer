// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/settings.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "mov/view/basemap.hpp"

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

}  // namespace

ParsedSettings parse_user_settings(const SettingsEntries& entries) {
  SettingsReader reader{entries};
  const UserSettings defaults;
  const UserSettings settings{
      .preferences =
          {.theme = reader.read(theme_key, defaults.preferences.theme),
           .updates_enabled = reader.read(updates_enabled_key,
                                          defaults.preferences.updates_enabled),
           .basemap = reader.read(basemap_key, defaults.preferences.basemap),
           .tile_cache =
               reader.read(tile_cache_key, defaults.preferences.tile_cache)},
      .remembered = {.first_run_dismissed =
                         reader.read(first_run_dismissed_key,
                                     defaults.remembered.first_run_dismissed)}};
  return ParsedSettings{.settings = settings,
                        .problems = std::move(reader).problems()};
}

SettingsEntries serialize_user_settings(const UserSettings& settings) {
  return {
      theme_key.entry(settings.preferences.theme),
      updates_enabled_key.entry(settings.preferences.updates_enabled),
      basemap_key.entry(settings.preferences.basemap),
      tile_cache_key.entry(settings.preferences.tile_cache),
      first_run_dismissed_key.entry(settings.remembered.first_run_dismissed),
  };
}

}  // namespace mov::view
