// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Appearance (docs/gui-design.md §6.2): the theme preference read and
// written through the SettingsStore, and dark resolved from it and the
// platform's scheme, which ui hands in.

#include <QObject>
#include <QVariant>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_tostring.hpp>
#include <string>

#include "mov/app/appearance.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/view/color_scheme.hpp"
#include "mov/view/settings.hpp"

namespace {

using mov::app::Appearance;
using mov::app::SettingsStore;
using mov::view::SystemScheme;
using mov::view::ThemePreference;
using mov::view::UserSettings;
using Theme = Appearance::Theme;

UserSettings with_theme(ThemePreference theme) {
  UserSettings settings;  // every other value its default
  settings.preferences.theme = theme;
  return settings;
}

/// Counts an Appearance's change signals.
struct SignalCounts {
  explicit SignalCounts(const Appearance& appearance) {
    QObject::connect(&appearance, &Appearance::themeChanged,
                     [this] { ++theme_changes; });
    QObject::connect(&appearance, &Appearance::darkChanged,
                     [this] { ++dark_changes; });
    QObject::connect(&appearance, &Appearance::reduceMotionChanged,
                     [this] { ++motion_changes; });
  }
  int theme_changes = 0;
  int dark_changes = 0;
  int motion_changes = 0;
};

}  // namespace

template <>
struct Catch::StringMaker<ThemePreference> {
  static std::string convert(ThemePreference preference) {
    switch (preference) {
      case ThemePreference::system:
        return "system";
      case ThemePreference::light:
        return "light";
      case ThemePreference::dark:
        return "dark";
    }
    return "ThemePreference(" + std::to_string(static_cast<int>(preference)) +
           ")";
  }
};

template <>
struct Catch::StringMaker<SystemScheme> {
  static std::string convert(SystemScheme scheme) {
    switch (scheme) {
      case SystemScheme::unknown:
        return "unknown";
      case SystemScheme::light:
        return "light";
      case SystemScheme::dark:
        return "dark";
    }
    return "SystemScheme(" + std::to_string(static_cast<int>(scheme)) + ")";
  }
};

TEST_CASE("Appearance resolves each preference against each system scheme",
          "[app][appearance]") {
  struct Case {
    ThemePreference preference;
    SystemScheme system;
    bool dark;
  };
  // Every pair: the view's rule (view::resolve_dark), reached through
  // Appearance.
  constexpr std::array cases{
      Case{.preference = ThemePreference::system,
           .system = SystemScheme::unknown,
           .dark = false},
      Case{.preference = ThemePreference::system,
           .system = SystemScheme::light,
           .dark = false},
      Case{.preference = ThemePreference::system,
           .system = SystemScheme::dark,
           .dark = true},
      Case{.preference = ThemePreference::light,
           .system = SystemScheme::unknown,
           .dark = false},
      Case{.preference = ThemePreference::light,
           .system = SystemScheme::light,
           .dark = false},
      Case{.preference = ThemePreference::light,
           .system = SystemScheme::dark,
           .dark = false},
      Case{.preference = ThemePreference::dark,
           .system = SystemScheme::unknown,
           .dark = true},
      Case{.preference = ThemePreference::dark,
           .system = SystemScheme::light,
           .dark = true},
      Case{.preference = ThemePreference::dark,
           .system = SystemScheme::dark,
           .dark = true},
  };
  for (const Case& c : cases) {
    SettingsStore store{with_theme(c.preference)};
    Appearance appearance{store};
    appearance.set_system_scheme(c.system);
    CAPTURE(c.preference, c.system);
    CHECK(appearance.dark() == c.dark);
  }
}

TEST_CASE("Appearance starts from the stored preference, Unknown as light",
          "[app][appearance]") {
  SECTION("System, before ui says the platform's scheme") {
    SettingsStore store{UserSettings{}};
    const Appearance appearance{store};
    CHECK(appearance.theme() == Theme::System);
    CHECK_FALSE(appearance.dark());
  }
  SECTION("a stored Dark") {
    SettingsStore store{with_theme(ThemePreference::dark)};
    const Appearance appearance{store};
    CHECK(appearance.theme() == Theme::Dark);
    CHECK(appearance.dark());
  }
}

TEST_CASE("Under System, Appearance follows the platform's scheme",
          "[app][appearance]") {
  SettingsStore store{UserSettings{}};
  Appearance appearance{store};
  const SignalCounts seen{appearance};
  appearance.set_system_scheme(SystemScheme::dark);
  CHECK(appearance.dark());
  CHECK(seen.dark_changes == 1);
  // The same scheme again: nothing changes.
  appearance.set_system_scheme(SystemScheme::dark);
  CHECK(seen.dark_changes == 1);
  appearance.set_system_scheme(SystemScheme::unknown);
  CHECK_FALSE(appearance.dark());
  CHECK(seen.dark_changes == 2);
  CHECK(seen.theme_changes == 0);
}

TEST_CASE("The user's preference overrides the platform's scheme",
          "[app][appearance]") {
  SettingsStore store{UserSettings{}};
  Appearance appearance{store};
  appearance.set_system_scheme(SystemScheme::dark);
  const SignalCounts seen{appearance};

  appearance.setTheme(Theme::Light);
  CHECK(appearance.theme() == Theme::Light);
  CHECK_FALSE(appearance.dark());
  CHECK(seen.theme_changes == 1);
  CHECK(seen.dark_changes == 1);
  // The platform changing its mind changes nothing now.
  appearance.set_system_scheme(SystemScheme::light);
  appearance.set_system_scheme(SystemScheme::dark);
  CHECK_FALSE(appearance.dark());
  CHECK(seen.dark_changes == 1);

  // Back to System: the platform's scheme, as last told, decides again.
  appearance.setTheme(Theme::System);
  CHECK(appearance.dark());
  CHECK(seen.theme_changes == 2);
  CHECK(seen.dark_changes == 2);
}

TEST_CASE("Appearance announces a new theme with dark already resolved",
          "[app][appearance]") {
  SettingsStore store{UserSettings{}};
  Appearance appearance{store};
  bool dark_when_announced = false;
  QObject::connect(&appearance, &Appearance::themeChanged,
                   [&] { dark_when_announced = appearance.dark(); });
  appearance.setTheme(Theme::Dark);
  CHECK(dark_when_announced);
}

TEST_CASE("Appearance ignores a theme that is none of the three",
          "[app][appearance]") {
  // An int written to the enum property, as QML may: the meta-object
  // passes it on unchecked.
  SettingsStore store{with_theme(ThemePreference::dark)};
  Appearance appearance{store};
  const SignalCounts seen{appearance};
  CHECK(appearance.setProperty("theme", QVariant{3}));
  CHECK(appearance.theme() == Theme::Dark);
  CHECK(store.current() == with_theme(ThemePreference::dark));
  CHECK(seen.theme_changes == 0);
}

TEST_CASE("Appearance writes the preference to the settings store",
          "[app][appearance]") {
  SettingsStore store{UserSettings{}};
  Appearance appearance{store};
  int stored = 0;
  QObject::connect(&store, &SettingsStore::changed, [&stored] { ++stored; });

  appearance.setTheme(Theme::Dark);
  CHECK(store.current() == with_theme(ThemePreference::dark));
  CHECK(stored == 1);
  // The same choice again is no change: nothing to save, nothing to tell.
  const SignalCounts seen{appearance};
  appearance.setTheme(Theme::Dark);
  CHECK(stored == 1);
  CHECK(seen.theme_changes == 0);
  CHECK(seen.dark_changes == 0);
}

TEST_CASE("Appearance follows a preference changed in the store",
          "[app][appearance]") {
  // As the Settings dialog may, through the store rather than Appearance.
  SettingsStore store{UserSettings{}};
  const Appearance appearance{store};
  const SignalCounts seen{appearance};
  store.update([](UserSettings& settings) {
    settings.preferences.theme = ThemePreference::dark;
  });
  CHECK(appearance.theme() == Theme::Dark);
  CHECK(appearance.dark());
  CHECK(seen.theme_changes == 1);
  CHECK(seen.dark_changes == 1);
  // Another setting's change leaves the theme alone.
  store.update([](UserSettings& settings) {
    settings.preferences.updates_enabled = false;
  });
  CHECK(seen.theme_changes == 1);
  CHECK(seen.dark_changes == 1);
}

TEST_CASE("Appearance keeps the wish to reduce motion in the settings",
          "[app][appearance]") {
  SettingsStore store{UserSettings{}};
  Appearance appearance{store};
  const SignalCounts seen{appearance};
  CHECK_FALSE(appearance.reduceMotion());  // decision 147

  appearance.setReduceMotion(true);
  CHECK(appearance.reduceMotion());
  CHECK(store.current().preferences.reduce_motion);
  CHECK(seen.motion_changes == 1);
  appearance.setReduceMotion(true);
  CHECK(seen.motion_changes == 1);

  store.update([](UserSettings& settings) {
    settings.preferences.reduce_motion = false;
  });
  CHECK_FALSE(appearance.reduceMotion());
  CHECK(seen.motion_changes == 2);
  CHECK(seen.theme_changes == 0);
}

TEST_CASE("A theme has the same meaning in app and in view",
          "[app][appearance]") {
  for (const ThemePreference preference :
       {ThemePreference::system, ThemePreference::light,
        ThemePreference::dark}) {
    CHECK(mov::app::to_preference(mov::app::to_theme(preference)) ==
          preference);
  }
  CHECK(mov::app::to_theme(ThemePreference::system) == Theme::System);
  CHECK(mov::app::to_theme(ThemePreference::light) == Theme::Light);
  CHECK(mov::app::to_theme(ThemePreference::dark) == Theme::Dark);
}
