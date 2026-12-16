// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/settings.hpp"

#include <string>
#include <string_view>
#include <utility>

namespace mov::view {

namespace {

// The keys, as the file names them (docs/gui-design.md §4.10).
constexpr std::string_view updates_enabled = "updates/enabled";

}  // namespace

ParsedSettings parse_user_settings(const SettingsEntries& entries) {
  SettingsReader reader{entries};
  const UserSettings defaults;
  const UserSettings settings{
      .preferences = {.updates_enabled =
                          reader.read(updates_enabled, Flag{},
                                      defaults.preferences.updates_enabled)},
      .remembered = {}};
  return ParsedSettings{.settings = settings,
                        .problems = std::move(reader).problems()};
}

SettingsEntries serialize_user_settings(const UserSettings& settings) {
  return {
      {std::string{updates_enabled},
       Flag::format(settings.preferences.updates_enabled)},
  };
}

}  // namespace mov::view
