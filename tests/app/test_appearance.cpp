// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Appearance (docs/gui-design.md §6.2): the theme preference read and
// written through the SettingsStore, and dark resolved from it and the
// platform's scheme, which ui hands in.

#include <QObject>
#include <catch2/catch_test_macros.hpp>
#include <vector>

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
  return UserSettings{.preferences = {.theme = theme, .updates_enabled = true},
                      .remembered = {}};
}

/// Counts an Appearance's change signals.
struct Signals {
  explicit Signals(const Appearance& appearance) {
    QObject::connect(&appearance, &Appearance::themeChanged,
                     [this] { ++theme; });
    QObject::connect(&appearance, &Appearance::darkChanged, [this] { ++dark; });
  }
  int theme = 0;
  int dark = 0;
};

}  // namespace

TEST_CASE("Appearance resolves each preference against each system scheme",
          "[app][appearance]") {
  struct Case {
    ThemePreference preference;
    SystemScheme system;
    bool dark;
  };
  // The view's rule (view::resolve_dark), reached through Appearance.
  const std::vector<Case> cases{
      {.preference = ThemePreference::system,
       .system = SystemScheme::unknown,
       .dark = false},
      {.preference = ThemePreference::system,
       .system = SystemScheme::light,
       .dark = false},
      {.preference = ThemePreference::system,
       .system = SystemScheme::dark,
       .dark = true},
      {.preference = ThemePreference::light,
       .system = SystemScheme::dark,
       .dark = false},
      {.preference = ThemePreference::light,
       .system = SystemScheme::unknown,
       .dark = false},
      {.preference = ThemePreference::dark,
       .system = SystemScheme::light,
       .dark = true},
      {.preference = ThemePreference::dark,
       .system = SystemScheme::unknown,
       .dark = true},
  };
  for (const Case& c : cases) {
    SettingsStore store{with_theme(c.preference)};
    Appearance appearance{store};
    appearance.set_system_scheme(c.system);
    CAPTURE(static_cast<int>(c.preference), static_cast<int>(c.system));
    CHECK(appearance.dark() == c.dark);
    CHECK(appearance.theme() == mov::app::to_theme(c.preference));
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
  const Signals seen{appearance};
  appearance.set_system_scheme(SystemScheme::dark);
  CHECK(appearance.dark());
  CHECK(seen.dark == 1);
  // The same scheme again: nothing changes.
  appearance.set_system_scheme(SystemScheme::dark);
  CHECK(seen.dark == 1);
  appearance.set_system_scheme(SystemScheme::unknown);
  CHECK_FALSE(appearance.dark());
  CHECK(seen.dark == 2);
  CHECK(seen.theme == 0);
}

TEST_CASE("The user's preference overrides the platform's scheme",
          "[app][appearance]") {
  SettingsStore store{UserSettings{}};
  Appearance appearance{store};
  appearance.set_system_scheme(SystemScheme::dark);
  const Signals seen{appearance};

  appearance.setTheme(Theme::Light);
  CHECK(appearance.theme() == Theme::Light);
  CHECK_FALSE(appearance.dark());
  CHECK(seen.theme == 1);
  CHECK(seen.dark == 1);
  // The platform changing its mind changes nothing now.
  appearance.set_system_scheme(SystemScheme::light);
  appearance.set_system_scheme(SystemScheme::dark);
  CHECK_FALSE(appearance.dark());
  CHECK(seen.dark == 1);

  // Back to System: the platform's scheme, as last told, decides again.
  appearance.setTheme(Theme::System);
  CHECK(appearance.dark());
  CHECK(seen.theme == 2);
  CHECK(seen.dark == 2);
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
  const Signals seen{appearance};
  appearance.setTheme(Theme::Dark);
  CHECK(stored == 1);
  CHECK(seen.theme == 0);
  CHECK(seen.dark == 0);
}

TEST_CASE("Appearance follows a preference changed in the store",
          "[app][appearance]") {
  // As the Settings dialog may, through the store rather than Appearance.
  SettingsStore store{UserSettings{}};
  const Appearance appearance{store};
  const Signals seen{appearance};
  store.update([](UserSettings& settings) {
    settings.preferences.theme = ThemePreference::dark;
  });
  CHECK(appearance.theme() == Theme::Dark);
  CHECK(appearance.dark());
  CHECK(seen.theme == 1);
  CHECK(seen.dark == 1);
  // Another setting's change leaves the theme alone.
  store.update([](UserSettings& settings) {
    settings.preferences.updates_enabled = false;
  });
  CHECK(seen.theme == 1);
  CHECK(seen.dark == 1);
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
