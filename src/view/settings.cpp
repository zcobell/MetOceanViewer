// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/settings.hpp"

#include <array>
#include <string>
#include <string_view>
#include <utility>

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

}  // namespace

ParsedSettings parse_user_settings(const SettingsEntries& entries) {
  SettingsReader reader{entries};
  const UserSettings defaults;
  const UserSettings settings{
      .preferences = {.theme =
                          reader.read(theme_key, defaults.preferences.theme),
                      .updates_enabled =
                          reader.read(updates_enabled_key,
                                      defaults.preferences.updates_enabled)},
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
      first_run_dismissed_key.entry(settings.remembered.first_run_dismissed),
  };
}

}  // namespace mov::view
