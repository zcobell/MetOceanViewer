// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// MapSettings (docs/gui-design.md §5.1, §5.5): the basemap from the theme,
// the user's choice and the Mapbox token, and what the map plugin and the
// sprites are given.

#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <optional>

#include "catalog_test_support.hpp"
#include "fake_mapbox_check.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/map_settings.hpp"
#include "mov/app/mapbox_setting.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/color_scheme.hpp"
#include "mov/view/settings.hpp"

namespace {

using mov::app::Appearance;
using mov::app::MapboxSetting;
using mov::app::MapboxVerdict;
using mov::app::MapSettings;
using mov::app::SettingsStore;
using mov::view::Basemap;
using namespace std::chrono_literals;

const std::filesystem::path cache_dir = "/scratch/cache";
const QString token_text = QStringLiteral("pk.eyJ1Ijoib3duZXIifQ.abc");

/// A MapSettings over its own store, Appearance and Mapbox token (no
/// keychain; a check that answers when told), and its signal counts.
struct Rig {
  explicit Rig(const mov::view::UserSettings& initial = {}) : store{initial} {
    QObject::connect(&map, &MapSettings::basemapChanged, [this] { ++changes; });
    QObject::connect(&map, &MapSettings::mapboxTokenChanged,
                     [this] { ++token_changes; });
  }

  /// Stores `token_text` as a token Mapbox accepted.
  void save_token(MapboxVerdict verdict = MapboxVerdict::accepted) {
    REQUIRE(mapbox.save(token_text));
    REQUIRE(check.answer(verdict));
    REQUIRE(mov::test::drive_until([this] { return not mapbox.busy(); }, 10s));
  }
  /// Drives until the token is known, answering its check with `verdict`.
  bool settle_token(MapboxVerdict verdict = MapboxVerdict::accepted) {
    return mov::test::drive_until(
        [this, verdict] {
          if (check.waiting() > 0) {
            check.answer(verdict);
          }
          return not mapbox.busy();
        },
        10s);
  }

  const mov::test::ScratchDir dir;
  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::FakeMapboxCheck check;
  mov::app::SecretStore secrets{
      mov::app::SecretStoreOptions::files_only(dir / "secrets")};
  MapboxSetting mapbox{secrets, check, time};
  mov::app::NotificationListModel toasts{time};
  SettingsStore store;
  Appearance appearance{store};
  MapSettings map{store, appearance, mapbox, toasts, cache_dir};
  int changes = 0;
  int token_changes = 0;
};

void set_theme(SettingsStore& store, mov::view::ThemePreference theme) {
  store.update(
      [theme](mov::view::UserSettings& s) { s.preferences.theme = theme; });
}

[[nodiscard]] QString toast_title(const mov::app::NotificationListModel& toasts,
                                  int row) {
  return toasts
      .data(toasts.index(row, 0), mov::app::NotificationListModel::TitleRole)
      .toString();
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
  CHECK(MapSettings::basemapNames() ==
        QStringList{QStringLiteral("Positron"), QStringLiteral("Dark"),
                    QStringLiteral("Liberty"), QStringLiteral("Mapbox")});
  CHECK(rig.map.chosenIndex() == -1);

  rig.map.chooseIndex(2);
  CHECK(rig.store.current().preferences.basemap == Basemap::liberty);
  CHECK(rig.map.chosenIndex() == 2);
  CHECK(rig.map.shown() == Basemap::liberty);
  CHECK(choices == 1);

  // Rows that are none change nothing.
  rig.map.chooseIndex(4);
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

TEST_CASE("each service's styles are its plugin's, in table order",
          "[app][map_settings]") {
  const Rig rig;
  CHECK(MapSettings::styleUrls(MapSettings::Service::OpenFreeMap) ==
        QStringList{
            QStringLiteral("https://tiles.openfreemap.org/styles/positron"),
            QStringLiteral("https://tiles.openfreemap.org/styles/dark"),
            QStringLiteral("https://tiles.openfreemap.org/styles/liberty")});
  CHECK(MapSettings::styleUrls(MapSettings::Service::Mapbox) ==
        QStringList{QStringLiteral("mapbox://styles/mapbox/light-v10"),
                    QStringLiteral("mapbox://styles/mapbox/dark-v10")});
  CHECK(rig.map.service() == MapSettings::Service::OpenFreeMap);
  CHECK(rig.map.attribution() ==
        QStringLiteral("© OpenFreeMap © OpenMapTiles "
                       "© OpenStreetMap contributors"));
  const QVariantList links = rig.map.attributionLinks();
  REQUIRE(links.size() == 3);
  CHECK(links.at(2).toMap().value(QStringLiteral("url")) ==
        QStringLiteral("https://www.openstreetmap.org/copyright"));
  CHECK(rig.map.attributionLogo().isEmpty());
  CHECK(rig.map.mapboxToken().isEmpty());
}

TEST_CASE("Mapbox with a checked token: its plugin, the theme's style",
          "[app][map_settings]") {
  Rig rig;
  rig.save_token();
  rig.map.choose(Basemap::mapbox);
  CHECK(rig.map.shown() == Basemap::mapbox);
  CHECK(rig.map.service() == MapSettings::Service::Mapbox);
  CHECK_FALSE(rig.map.fallback());
  CHECK(rig.map.mapTypeIndex() == 0);
  CHECK(rig.map.mapboxToken() == token_text);
  CHECK(rig.changes == 1);
  CHECK(rig.token_changes == 1);
  // Its attribution as the terms require (view::basemap_table).
  CHECK(rig.map.attribution() ==
        QStringLiteral("© Mapbox © OpenStreetMap Improve this map"));
  CHECK(rig.map.attributionLogo() == QStringLiteral("images/mapbox-logo.svg"));
  CHECK(rig.map.attributionLinks().at(2).toMap().value(QStringLiteral("url")) ==
        QStringLiteral("https://www.mapbox.com/map-feedback"));

  // The dark theme moves it to its dark style, in the same plugin.
  set_theme(rig.store, mov::view::ThemePreference::dark);
  CHECK(rig.map.shown() == Basemap::mapbox);
  CHECK(rig.map.mapTypeIndex() == 1);
  CHECK(rig.changes == 2);
  CHECK(rig.token_changes == 1);

  // Back to OpenFreeMap: the token is no longer the map's.
  rig.map.choose(Basemap::liberty);
  CHECK(rig.map.service() == MapSettings::Service::OpenFreeMap);
  CHECK(rig.map.mapboxToken().isEmpty());
  CHECK(rig.token_changes == 2);
  CHECK(rig.toasts.rowCount({}) == 0);
}

TEST_CASE("a Mapbox pick loads the token, and shows it once checked",
          "[app][map_settings]") {
  Rig rig;
  {
    // Stored in an earlier session.
    MapboxSetting earlier{rig.secrets, rig.check, rig.time};
    REQUIRE(earlier.save(token_text));
    REQUIRE(rig.check.answer(MapboxVerdict::accepted));
    REQUIRE(
        mov::test::drive_until([&earlier] { return not earlier.busy(); }, 10s));
  }
  rig.map.choose(Basemap::mapbox);
  // Until the token is read and checked: the theme's basemap.
  CHECK(rig.mapbox.busy());
  CHECK(rig.map.shown() == Basemap::positron);
  CHECK(rig.map.fallback());
  REQUIRE(rig.settle_token());
  CHECK(rig.map.shown() == Basemap::mapbox);
  CHECK(rig.map.mapboxToken() == token_text);
  CHECK_FALSE(rig.map.fallback());
  CHECK(rig.toasts.rowCount({}) == 0);
}

TEST_CASE("a stored Mapbox pick is loaded from the start",
          "[app][map_settings]") {
  mov::view::UserSettings settings;
  settings.preferences.basemap = Basemap::mapbox;
  Rig rig{settings};
  CHECK(rig.map.chosenIndex() == 3);
  CHECK(rig.mapbox.busy());
  CHECK(rig.map.shown() == Basemap::positron);
  REQUIRE(rig.settle_token());
  // No token stored: a warning, and the way back.
  CHECK(rig.mapbox.state() == MapboxSetting::State::Absent);
  CHECK(rig.map.shown() == Basemap::positron);
  REQUIRE(rig.toasts.rowCount({}) == 1);
  CHECK(toast_title(rig.toasts, 0) ==
        QStringLiteral("The map shows OpenFreeMap"));
}

TEST_CASE("without a usable token, a toast offers OpenFreeMap",
          "[app][map_settings]") {
  Rig rig;
  rig.map.choose(Basemap::mapbox);
  REQUIRE(rig.settle_token());
  CHECK(rig.map.fallback());
  REQUIRE(rig.toasts.rowCount({}) == 1);
  CHECK(rig.toasts
            .data(rig.toasts.index(0, 0),
                  mov::app::NotificationListModel::ActionsRole)
            .toStringList() == QStringList{QStringLiteral("Use OpenFreeMap")});

  SECTION("its action follows the theme again") {
    rig.toasts.act(0, 0);
    CHECK(rig.store.current().preferences.basemap == std::nullopt);
    CHECK_FALSE(rig.map.fallback());
    CHECK(rig.toasts.rowCount({}) == 0);
  }

  SECTION("a token saved takes it back, and Mapbox shows") {
    REQUIRE(rig.mapbox.save(token_text));
    REQUIRE(rig.check.answer(MapboxVerdict::accepted));
    REQUIRE(mov::test::drive_until(
        [&rig] { return rig.map.shown() == Basemap::mapbox; }, 10s));
    CHECK(rig.toasts.rowCount({}) == 0);
    CHECK(rig.map.mapboxToken() == token_text);

    // Removed again: back to the theme's, and the toast again.
    rig.mapbox.remove();
    REQUIRE(mov::test::drive_until(
        [&rig] { return rig.map.shown() == Basemap::positron; }, 10s));
    CHECK(rig.map.mapboxToken().isEmpty());
    CHECK(rig.toasts.rowCount({}) == 1);
  }

  SECTION("another basemap takes it back") {
    rig.map.choose(Basemap::dark);
    CHECK(rig.toasts.rowCount({}) == 0);
    CHECK_FALSE(rig.map.fallback());
  }
}

TEST_CASE("a refused token falls back with its own words",
          "[app][map_settings]") {
  Rig rig;
  {
    MapboxSetting earlier{rig.secrets, rig.check, rig.time};
    REQUIRE(earlier.save(token_text));
    REQUIRE(rig.check.answer(MapboxVerdict::accepted));
    REQUIRE(
        mov::test::drive_until([&earlier] { return not earlier.busy(); }, 10s));
  }
  rig.map.choose(Basemap::mapbox);
  REQUIRE(rig.settle_token(MapboxVerdict::rejected));
  CHECK(rig.map.shown() == Basemap::positron);
  REQUIRE(rig.toasts.rowCount({}) == 1);
  CHECK(rig.toasts
            .data(rig.toasts.index(0, 0),
                  mov::app::NotificationListModel::BodyRole)
            .toString()
            .startsWith(QStringLiteral("Mapbox refused your access token.")));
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
