// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/settings.hpp"

#include <array>
#include <expected>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/core/unit_system.hpp"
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
  static constexpr std::string_view system_token = "System";

  [[nodiscard]] static std::expected<DisplayZone, ValueFault> parse(
      std::string_view text) {
    if (text == system_token) {
      return SystemZone{};
    }
    return ZoneId::make(text)
        .transform([](ZoneId id) -> DisplayZone { return id; })
        .transform_error([](ZoneIdError) { return ValueFault::unreadable; });
  }
  [[nodiscard]] static std::string format(const DisplayZone& zone) {
    return std::visit(
        core::Overloaded{
            [](SystemZone) { return std::string{system_token}; },
            [](const ZoneId& id) { return std::string{id.view()}; }},
        zone);
  }
};
constexpr SettingKey<DisplayZone, ZoneCodec> display_zone_key{
    .name = "defaults/displayZone", .codec = {}};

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
                                           defaults.preferences.display.zone)}},
      .remembered = {}};
  return ParsedSettings{.settings = settings,
                        .problems = std::move(reader).problems()};
}

SettingsEntries serialize_user_settings(const UserSettings& settings) {
  return {
      theme_key.entry(settings.preferences.theme),
      updates_enabled_key.entry(settings.preferences.updates_enabled),
      units_key.entry(settings.preferences.display.units),
      display_zone_key.entry(settings.preferences.display.zone),
  };
}

}  // namespace mov::view
