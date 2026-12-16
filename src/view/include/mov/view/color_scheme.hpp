// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>

namespace mov::view {

/// The user's theme choice: the `appearance/theme` setting
/// (docs/gui-design.md section 4.10), whose key G3a adds.
enum class ThemePreference : std::uint8_t { system, light, dark };

/// What the platform says its color scheme is (Qt::ColorScheme). Never a
/// setting: the platform's, read when it changes. Unknown is
/// common: under xcb without a desktop, on the offscreen platform, and with
/// GNOME or KDE but no D-Bus (docs/gui-design.md section 2.2).
enum class SystemScheme : std::uint8_t { unknown, light, dark };

/// Whether the theme is dark (docs/gui-design.md section 6.2, decision 49):
/// Light and Dark are what they say; System follows the platform and takes
/// Unknown as light.
[[nodiscard]] constexpr bool resolve_dark(ThemePreference preference,
                                          SystemScheme system) noexcept {
  switch (preference) {
    case ThemePreference::light:
      return false;
    case ThemePreference::dark:
      return true;
    case ThemePreference::system:
      break;
  }
  return system == SystemScheme::dark;
}

}  // namespace mov::view
