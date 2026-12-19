// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// MapSettings (docs/gui-design.md §5.1, §5.5): the basemap from the theme
// and the user's choice, and what the map plugin and the sprites are given.

#include <QObject>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <optional>

#include "mov/app/appearance.hpp"
#include "mov/app/map_settings.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/color_scheme.hpp"
#include "mov/view/settings.hpp"

namespace {

using mov::app::Appearance;
using mov::app::MapSettings;
using mov::app::SettingsStore;
using mov::view::Basemap;

const std::filesystem::path cache_dir = "/scratch/cache";

/// A MapSettings over its own store and Appearance, and its signal count.
struct Rig {
  explicit Rig(const mov::view::UserSettings& initial = {}) : store{initial} {
    QObject::connect(&map, &MapSettings::basemapChanged, [this] { ++changes; });
  }
  SettingsStore store;
  Appearance appearance{store};
  MapSettings map{store, appearance, cache_dir};
  int changes = 0;
};

void set_theme(SettingsStore& store, mov::view::ThemePreference theme) {
  store.update(
      [theme](mov::view::UserSettings& s) { s.preferences.theme = theme; });
}

}  // namespace

TEST_CASE("the basemap follows the theme", "[app][map_settings]") {
  Rig rig;
  CHECK(rig.map.shown() == Basemap::positron);
  CHECK(rig.map.mapTypeIndex() == 0);

  set_theme(rig.store, mov::view::ThemePreference::dark);
  CHECK(rig.map.shown() == Basemap::dark);
  CHECK(rig.map.mapTypeIndex() == 1);
  CHECK(rig.changes == 1);

  // The platform's scheme reaches it through Appearance.
  set_theme(rig.store, mov::view::ThemePreference::system);
  CHECK(rig.map.shown() == Basemap::positron);
  rig.appearance.set_system_scheme(mov::view::SystemScheme::dark);
  CHECK(rig.map.shown() == Basemap::dark);
  CHECK(rig.changes == 3);

  // A settings change that leaves the basemap alone emits nothing.
  rig.store.update([](mov::view::UserSettings& s) {
    s.preferences.updates_enabled = false;
  });
  CHECK(rig.changes == 3);
}

TEST_CASE("the user's basemap holds in both themes", "[app][map_settings]") {
  Rig rig;
  rig.map.choose(Basemap::liberty);
  CHECK(rig.store.current().preferences.basemap == Basemap::liberty);
  CHECK(rig.map.shown() == Basemap::liberty);
  CHECK(rig.map.mapTypeIndex() == 2);
  CHECK(rig.changes == 1);

  set_theme(rig.store, mov::view::ThemePreference::dark);
  CHECK(rig.map.shown() == Basemap::liberty);
  CHECK(rig.changes == 1);

  // Following the theme again.
  rig.map.choose(std::nullopt);
  CHECK(rig.store.current().preferences.basemap == std::nullopt);
  CHECK(rig.map.shown() == Basemap::dark);
  CHECK(rig.changes == 2);
}

TEST_CASE("the picker's rows choose a basemap or the theme's",
          "[app][map_settings]") {
  Rig rig;
  int choices = 0;
  QObject::connect(&rig.map, &MapSettings::choiceChanged, [&] { ++choices; });
  CHECK(MapSettings::basemapNames() == QStringList{QStringLiteral("Positron"),
                                                   QStringLiteral("Dark"),
                                                   QStringLiteral("Liberty")});
  CHECK(rig.map.chosenIndex() == -1);

  rig.map.chooseIndex(2);
  CHECK(rig.store.current().preferences.basemap == Basemap::liberty);
  CHECK(rig.map.chosenIndex() == 2);
  CHECK(rig.map.shown() == Basemap::liberty);
  CHECK(choices == 1);

  // Rows that are none change nothing.
  rig.map.chooseIndex(3);
  rig.map.chooseIndex(-2);
  CHECK(rig.map.chosenIndex() == 2);
  CHECK(choices == 1);

  // Dark picked in the light theme, then the theme's again.
  rig.map.chooseIndex(1);
  CHECK(rig.map.shown() == Basemap::dark);
  rig.map.chooseIndex(-1);
  CHECK(rig.store.current().preferences.basemap == std::nullopt);
  CHECK(rig.map.chosenIndex() == -1);
  CHECK(rig.map.shown() == Basemap::positron);
  CHECK(choices == 3);
  // A theme change is no choice.
  set_theme(rig.store, mov::view::ThemePreference::dark);
  CHECK(choices == 3);
}

TEST_CASE("a stored basemap is shown from the start", "[app][map_settings]") {
  mov::view::UserSettings settings;
  settings.preferences.basemap = Basemap::dark;
  const Rig rig{settings};
  CHECK(rig.map.shown() == Basemap::dark);
  CHECK(rig.map.chosenIndex() == 1);
  CHECK(rig.changes == 0);
}

TEST_CASE("every basemap is one of the plugin's styles, in table order",
          "[app][map_settings]") {
  const Rig rig;
  const QStringList urls = rig.map.styleUrls();
  REQUIRE(urls.size() ==
          static_cast<qsizetype>(mov::view::basemap_table.size()));
  CHECK(urls.at(0) ==
        QStringLiteral("https://tiles.openfreemap.org/styles/positron"));
  CHECK(urls.at(1) ==
        QStringLiteral("https://tiles.openfreemap.org/styles/dark"));
  CHECK(urls.at(2) ==
        QStringLiteral("https://tiles.openfreemap.org/styles/liberty"));
  CHECK(rig.map.attribution() ==
        QStringLiteral("© OpenFreeMap © OpenMapTiles "
                       "© OpenStreetMap contributors"));
}

TEST_CASE("the tile cache and the sprites live in the map's cache directory",
          "[app][map_settings]") {
  mov::view::UserSettings settings;
  settings.preferences.tile_cache = *mov::view::TileCacheMiB::make(512);
  const Rig rig{settings};
  CHECK(rig.map.tileCacheDirectory() ==
        QStringLiteral("/scratch/cache/maplibre"));
  CHECK(rig.map.spriteDirectory() == QStringLiteral("/scratch/cache/sprites"));
  CHECK(rig.map.tileCacheSize() == QStringLiteral("536870912"));
}

TEST_CASE("the default tile cache is 1024 MiB", "[app][map_settings]") {
  // Decision 98.
  const Rig rig;
  CHECK(rig.map.tileCacheSize() == QStringLiteral("1073741824"));
}

TEST_CASE("the largest tile cache is the most the plugin reads",
          "[app][map_settings]") {
  mov::view::UserSettings settings;
  settings.preferences.tile_cache =
      *mov::view::TileCacheMiB::make(mov::view::TileCacheMiB::max);
  const Rig rig{settings};
  CHECK(rig.map.tileCacheSize() == QStringLiteral("2146435072"));
}
