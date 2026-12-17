// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/settings.hpp"

#include <string>
#include <utility>

namespace mov::view {

namespace {

// The keys (docs/gui-design.md §4.10).
constexpr SettingKey<bool, Flag> updates_enabled_key{.name = "updates/enabled",
                                                     .codec = {}};

}  // namespace

ParsedSettings parse_user_settings(const SettingsEntries& entries) {
  SettingsReader reader{entries};
  const UserSettings defaults;
  const UserSettings settings{
      .preferences = {.updates_enabled =
                          reader.read(updates_enabled_key,
                                      defaults.preferences.updates_enabled)},
      .remembered = {}};
  return ParsedSettings{.settings = settings,
                        .problems = std::move(reader).problems()};
}

SettingsEntries serialize_user_settings(const UserSettings& settings) {
  return {
      updates_enabled_key.entry(settings.preferences.updates_enabled),
  };
}

}  // namespace mov::view
