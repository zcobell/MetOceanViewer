// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// MapSettings (docs/gui-design.md §5.1, §5.5): the basemap from the theme,
// the user's choice and the Mapbox token, and what the map plugin and the
// sprites are given.

#include <QAbstractItemModel>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <utility>

#include "catalog_test_support.hpp"
#include "fake_keychain.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/map_settings.hpp"
#include "mov/app/mapbox_setting.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/test/fake_mapbox_check.hpp"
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
  MapSettings map{{.settings = store,
                   .appearance = appearance,
                   .mapbox = mapbox,
                   .toasts = toasts,
                   .timers = time},
                  cache_dir};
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
  CHECK(rig.store.current().preferences.basemap.basemap() == Basemap::liberty);
  CHECK(rig.map.shown() == Basemap::liberty);
  CHECK(rig.map.mapTypeIndex() == 2);
  CHECK(rig.changes == 1);

  set_theme(rig.store, mov::view::ThemePreference::dark);
  CHECK(rig.map.shown() == Basemap::liberty);
  CHECK(rig.changes == 1);

  // Following the theme again.
  rig.map.choose(std::nullopt);
  CHECK(rig.store.current().preferences.basemap.basemap() == std::nullopt);
  CHECK(rig.map.shown() == Basemap::dark);
  CHECK(rig.changes == 2);
}

TEST_CASE("the picker's rows choose a basemap or the theme's",
          "[app][map_settings]") {
  Rig rig;
  int choices = 0;
  QObject::connect(&rig.map, &MapSettings::choiceChanged, [&] { ++choices; });
  CHECK(MapSettings::basemapNames() ==
        QStringList{QStringLiteral("Light"), QStringLiteral("Dark"),
                    QStringLiteral("Color"), QStringLiteral("Mapbox"),
                    QStringLiteral("Mapbox Streets"),
                    QStringLiteral("Mapbox Outdoors"),
                    QStringLiteral("Mapbox Satellite")});
  CHECK(MapSettings::serviceRows() == QList<int>{0, 3});
  CHECK(MapSettings::satelliteRow() == 6);
  CHECK(rig.map.chosenIndex() == -1);

  rig.map.chooseIndex(2);
  CHECK(rig.store.current().preferences.basemap.basemap() == Basemap::liberty);
  CHECK(rig.map.chosenIndex() == 2);
  CHECK(rig.map.shown() == Basemap::liberty);
  CHECK(choices == 1);

  // Rows that are none change nothing.
  rig.map.chooseIndex(7);
  rig.map.chooseIndex(-2);
  CHECK(rig.map.chosenIndex() == 2);
  CHECK(choices == 1);

  // Dark picked in the light theme, then the theme's again.
  rig.map.chooseIndex(1);
  CHECK(rig.map.shown() == Basemap::dark);
  rig.map.chooseIndex(-1);
  CHECK(rig.store.current().preferences.basemap.basemap() == std::nullopt);
  CHECK(rig.map.chosenIndex() == -1);
  CHECK(rig.map.shown() == Basemap::positron);
  CHECK(choices == 3);
  // A theme change is no choice.
  set_theme(rig.store, mov::view::ThemePreference::dark);
  CHECK(choices == 3);
}

// Decision 162.
TEST_CASE("Satellite is one row, its labels turned on and off",
          "[app][map_settings]") {
  Rig rig;
  rig.save_token();
  int choices = 0;
  int labels = 0;
  QObject::connect(&rig.map, &MapSettings::choiceChanged, [&] { ++choices; });
  QObject::connect(&rig.map, &MapSettings::satelliteLabelsChanged,
                   [&] { ++labels; });
  // On at first.
  CHECK(rig.map.satelliteLabels());
  rig.map.chooseIndex(MapSettings::satelliteRow());
  CHECK(rig.map.shown() == Basemap::mapbox_satellite_streets);
  CHECK(rig.map.chosenIndex() == 6);
  CHECK(choices == 1);
  CHECK(labels == 0);

  // Off: the same row, another map type of the same map.
  const int tokens = rig.token_changes;
  rig.map.setSatelliteLabels(false);
  CHECK(rig.map.shown() == Basemap::mapbox_satellite);
  CHECK(rig.map.chosenIndex() == 6);
  CHECK_FALSE(rig.map.satelliteLabels());
  CHECK(rig.map.mapTypeIndex() == 4);
  CHECK(rig.token_changes == tokens);
  CHECK(labels == 1);

  // Remembered over another style, which they leave alone.
  rig.map.chooseIndex(2);
  CHECK_FALSE(rig.map.satelliteLabels());
  rig.map.chooseIndex(6);
  CHECK(rig.map.shown() == Basemap::mapbox_satellite);
  rig.map.chooseIndex(-1);
  const int changes = rig.changes;
  rig.map.setSatelliteLabels(true);
  CHECK(rig.map.satelliteLabels());
  CHECK(rig.changes == changes);
  CHECK(rig.map.chosenIndex() == -1);
}

TEST_CASE("Satellite without a token keeps its labels to choose",
          "[app][map_settings]") {
  Rig rig;
  rig.map.chooseIndex(6);
  REQUIRE(rig.settle_token());
  REQUIRE(rig.toasts.rowCount({}) == 1);
  CHECK(rig.map.fallback());
  CHECK(rig.map.chosenIndex() == 6);
  rig.map.setSatelliteLabels(false);
  CHECK(rig.map.chosenIndex() == 6);
  CHECK(rig.map.shown() == Basemap::positron);
  // The reason is on the screen once.
  CHECK(rig.toasts.rowCount({}) == 1);
}

TEST_CASE("a stored basemap is shown from the start", "[app][map_settings]") {
  mov::view::UserSettings settings;
  settings.preferences.basemap = mov::view::BasemapChoice{Basemap::dark};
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
        QStringList{
            QStringLiteral("mapbox://styles/mapbox/light-v10"),
            QStringLiteral("mapbox://styles/mapbox/dark-v10"),
            QStringLiteral("mapbox://styles/mapbox/streets-v11"),
            QStringLiteral("mapbox://styles/mapbox/outdoors-v11"),
            QStringLiteral("mapbox://styles/mapbox/satellite-v9"),
            QStringLiteral("mapbox://styles/mapbox/satellite-streets-v11")});
  CHECK(rig.map.service() == MapSettings::Service::OpenFreeMap);
  CHECK(rig.map.attribution() ==
        QStringLiteral("© OpenFreeMap © OpenMapTiles "
                       "© OpenStreetMap contributors"));
  const QVariantList links = rig.map.attributionLinks();
  REQUIRE(links.size() == 3);
  CHECK(links.at(2).toMap().value(QStringLiteral("url")) ==
        QStringLiteral("https://www.openstreetmap.org/copyright"));
  CHECK(rig.map.attributionLogo().isEmpty());
  CHECK(rig.map.attributionLogoName().isEmpty());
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
  CHECK(rig.map.attributionLogoName() == QStringLiteral("Mapbox logo"));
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

// Main.qml makes the map again when the service or the token changes.
TEST_CASE("from one Mapbox basemap to another only the map type changes",
          "[app][map_settings]") {
  Rig rig;
  rig.save_token();
  rig.map.choose(Basemap::mapbox);
  CHECK_FALSE(rig.map.imagery());
  const int tokens = rig.token_changes;
  const std::size_t asked = rig.check.asked.size();
  const std::array rows{
      std::pair{Basemap::mapbox_streets, 2},
      std::pair{Basemap::mapbox_outdoors, 3},
      std::pair{Basemap::mapbox_satellite, 4},
      std::pair{Basemap::mapbox_satellite_streets, 5},
      std::pair{Basemap::mapbox, 0},
  };
  int changes = rig.changes;
  for (const auto& [basemap, map_type] : rows) {
    rig.map.choose(basemap);
    CHECK(rig.map.shown() == basemap);
    CHECK(rig.map.mapTypeIndex() == map_type);
    CHECK(rig.changes == ++changes);
    CHECK(rig.map.imagery() == mov::view::info(basemap).imagery);
    CHECK(rig.map.attribution().contains(QStringLiteral("© Maxar")) ==
          rig.map.imagery());
    CHECK(rig.map.attributionLogo() ==
          QStringLiteral("images/mapbox-logo.svg"));
    CHECK_FALSE(rig.map.diskCache());
    CHECK(rig.map.service() == MapSettings::Service::Mapbox);
    CHECK(rig.map.mapboxToken() == token_text);
  }
  CHECK(rig.token_changes == tokens);
  CHECK(rig.check.asked.size() == asked);
  CHECK(rig.toasts.rowCount({}) == 0);

  // The satellite styles have one look: the theme changes nothing shown.
  rig.map.choose(Basemap::mapbox_satellite);
  changes = rig.changes;
  set_theme(rig.store, mov::view::ThemePreference::dark);
  CHECK(rig.map.mapTypeIndex() == 4);
  CHECK(rig.changes == changes);
}

namespace {

/// Stores `token_text` in an earlier session's MapboxSetting.
void store_earlier(Rig& rig) {
  MapboxSetting earlier{rig.secrets, rig.check, rig.time};
  REQUIRE(earlier.save(token_text));
  REQUIRE(rig.check.answer(MapboxVerdict::accepted));
  REQUIRE(
      mov::test::drive_until([&earlier] { return not earlier.busy(); }, 10s));
}

[[nodiscard]] QString toast_body(const mov::app::NotificationListModel& toasts,
                                 int row) {
  return toasts
      .data(toasts.index(row, 0), mov::app::NotificationListModel::BodyRole)
      .toString();
}

}  // namespace

TEST_CASE("a Mapbox pick loads the token, and shows it while it is checked",
          "[app][map_settings]") {
  Rig rig;
  store_earlier(rig);
  rig.map.choose(Basemap::mapbox);
  // Until the token is read: the theme's basemap.
  CHECK(rig.mapbox.busy());
  CHECK(rig.map.shown() == Basemap::positron);
  CHECK(rig.map.fallback());
  CHECK(rig.map.diskCache());
  // Read: Mapbox at once, while Mapbox is asked (decision 117).
  REQUIRE(mov::test::drive_until(
      [&rig] { return rig.mapbox.state() == MapboxSetting::State::Checking; },
      10s));
  CHECK(rig.map.shown() == Basemap::mapbox);
  CHECK(rig.map.mapboxToken() == token_text);
  CHECK_FALSE(rig.map.fallback());
  CHECK_FALSE(rig.map.diskCache());
  const int changes = rig.changes;
  REQUIRE(rig.check.answer(MapboxVerdict::accepted));
  // Accepted: nothing to make again.
  CHECK(rig.changes == changes);
  CHECK(rig.toasts.rowCount({}) == 0);
}

TEST_CASE("Mapbox unreachable: OpenFreeMap and a toast, then Mapbox again",
          "[app][map_settings]") {
  Rig rig;
  store_earlier(rig);
  rig.map.choose(Basemap::mapbox);
  REQUIRE(mov::test::drive_until(
      [&rig] { return rig.mapbox.state() == MapboxSetting::State::Checking; },
      10s));
  REQUIRE(rig.check.answer(MapboxVerdict::unreachable));
  CHECK(rig.map.shown() == Basemap::positron);
  CHECK(rig.map.diskCache());
  REQUIRE(rig.toasts.rowCount({}) == 1);
  CHECK(toast_body(rig.toasts, 0)
            .startsWith(QStringLiteral("Mapbox cannot be reached.")));
  // Asked again later; it answers.
  rig.time.advance(mov::app::mapbox_retry_first);
  REQUIRE(rig.check.answer(MapboxVerdict::accepted));
  CHECK(rig.map.shown() == Basemap::mapbox);
  CHECK(rig.map.mapboxToken() == token_text);
  CHECK(rig.toasts.rowCount({}) == 0);

  SECTION("a new reason replaces the toast") {
    rig.mapbox.recheck();  // Accepted: nothing
    CHECK(rig.check.waiting() == 0);
    REQUIRE(rig.mapbox.save(QStringLiteral("pk.next")));
    REQUIRE(rig.check.answer(MapboxVerdict::unreachable));
    REQUIRE(mov::test::drive_until(
        [&rig] { return rig.toasts.rowCount({}) == 1; }, 10s));
    rig.mapbox.recheck();
    REQUIRE(rig.check.answer(MapboxVerdict::rejected));
    REQUIRE(rig.toasts.rowCount({}) == 1);
    CHECK(toast_body(rig.toasts, 0)
              .startsWith(QStringLiteral("Mapbox refused your access token.")));
  }
}

TEST_CASE("a stored Mapbox pick with a stored token: Mapbox from the start",
          "[app][map_settings]") {
  mov::view::UserSettings settings;
  settings.preferences.basemap = mov::view::BasemapChoice{Basemap::mapbox};
  const mov::test::ScratchDir dir;
  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::FakeMapboxCheck check;
  const mov::app::SecretStore secrets{
      mov::app::SecretStoreOptions::files_only(dir / "secrets")};
  {
    MapboxSetting earlier{secrets, check, time};
    REQUIRE(earlier.save(token_text));
    REQUIRE(check.answer(MapboxVerdict::accepted));
    REQUIRE(
        mov::test::drive_until([&earlier] { return not earlier.busy(); }, 10s));
  }
  MapboxSetting mapbox{secrets, check, time};
  mov::app::NotificationListModel toasts{time};
  SettingsStore store{settings};
  const Appearance appearance{store};
  MapSettings map{{.settings = store,
                   .appearance = appearance,
                   .mapbox = mapbox,
                   .toasts = toasts,
                   .timers = time},
                  cache_dir};
  // Not settled while the token is read: the map waits.
  CHECK_FALSE(map.basemapSettled());
  REQUIRE(mov::test::drive_until([&map] { return map.basemapSettled(); }, 10s));
  CHECK(mapbox.state() == MapboxSetting::State::Checking);
  CHECK(map.shown() == Basemap::mapbox);
  CHECK(map.mapboxToken() == token_text);
  CHECK(toasts.rowCount({}) == 0);
}

TEST_CASE("the start waits for the token's read only so long",
          "[app][map_settings]") {
  mov::view::UserSettings settings;
  settings.preferences.basemap = mov::view::BasemapChoice{Basemap::mapbox};
  const mov::test::ScratchDir dir;
  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::FakeMapboxCheck check;
  auto keychain = std::make_shared<mov::test::FakeKeychainState>(
      mov::test::FakeKeychainState::Mode::hang);
  const mov::app::SecretStore secrets{
      {.keychain = std::make_unique<mov::test::FakeKeychain>(keychain),
       .fallback_dir = dir / "data"}};
  MapboxSetting mapbox{secrets, check, time};
  mov::app::NotificationListModel toasts{time};
  SettingsStore store{settings};
  const Appearance appearance{store};
  const MapSettings map{{.settings = store,
                         .appearance = appearance,
                         .mapbox = mapbox,
                         .toasts = toasts,
                         .timers = time},
                        cache_dir};
  CHECK_FALSE(map.basemapSettled());
  time.advance(MapSettings::map_token_wait - 1ms);
  CHECK_FALSE(map.basemapSettled());
  time.advance(1ms);
  CHECK(map.basemapSettled());
  CHECK(map.shown() == Basemap::positron);
  // The keychain thread runs one job at a time for the whole process:
  // answer the held read, so the next tests' jobs run.
  REQUIRE(mov::test::drive_until([&] { return keychain->held() == 1; }, 10s));
  keychain->answer_held(
      {.status = mov::test::FakeKeychainState::KeychainStatus::not_found});
  REQUIRE(mov::test::drive_until([&mapbox] { return not mapbox.busy(); }, 10s));
}

TEST_CASE("another Mapbox style does not ask a silent keychain again",
          "[app][map_settings]") {
  mov::view::UserSettings settings;
  settings.preferences.basemap = mov::view::BasemapChoice{Basemap::mapbox};
  const mov::test::ScratchDir dir;
  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::FakeMapboxCheck check;
  auto keychain = std::make_shared<mov::test::FakeKeychainState>(
      mov::test::FakeKeychainState::Mode::hang);
  const mov::app::SecretStore secrets{
      {.keychain = std::make_unique<mov::test::FakeKeychain>(keychain),
       .fallback_dir = dir / "data"}};
  MapboxSetting mapbox{secrets, check, time};
  mov::app::NotificationListModel toasts{time};
  SettingsStore store{settings};
  const Appearance appearance{store};
  MapSettings map{{.settings = store,
                   .appearance = appearance,
                   .mapbox = mapbox,
                   .toasts = toasts,
                   .timers = time},
                  cache_dir};
  REQUIRE(mov::test::drive_until([&] { return keychain->held() == 1; }, 10s));
  time.advance(mov::app::mapbox_setting_bound);
  REQUIRE(mov::test::drive_until([&mapbox] { return not mapbox.busy(); }, 10s));
  REQUIRE(mapbox.state() == MapboxSetting::State::Unknown);

  map.choose(Basemap::mapbox_streets);
  CHECK_FALSE(mapbox.busy());
  // So the first read's late answer still counts.
  keychain->answer_held(
      {.status = mov::test::FakeKeychainState::KeychainStatus::not_found});
  REQUIRE(mov::test::drive_until(
      [&mapbox] { return mapbox.state() != MapboxSetting::State::Unknown; },
      10s));
  CHECK(mapbox.state() == MapboxSetting::State::Absent);
  CHECK(keychain->call_count() == 1);
}

TEST_CASE("the start does not wait for a basemap without a token",
          "[app][map_settings]") {
  const Rig rig;
  CHECK(rig.map.basemapSettled());
}

TEST_CASE("a stored Mapbox pick is loaded from the start",
          "[app][map_settings]") {
  mov::view::UserSettings settings;
  settings.preferences.basemap = mov::view::BasemapChoice{Basemap::mapbox};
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
            .toStringList() == QStringList{QStringLiteral("Use OpenFreeMap"),
                                           QStringLiteral("Open Settings")});

  SECTION("its action follows the theme again") {
    rig.toasts.act(0, 0);
    CHECK(rig.store.current().preferences.basemap.basemap() == std::nullopt);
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

    // Removed again: back to the theme's at once, and the toast again
    // once the store answers.
    rig.mapbox.remove();
    CHECK(rig.map.shown() == Basemap::positron);
    CHECK(rig.map.mapboxToken().isEmpty());
    REQUIRE(mov::test::drive_until(
        [&rig] { return rig.toasts.rowCount({}) == 1; }, 10s));
    CHECK(toast_body(rig.toasts, 0)
              .startsWith(QStringLiteral("Mapbox needs your access token.")));
  }

  SECTION("each further pick of a Mapbox basemap says it again") {
    rig.toasts.dismiss(0);
    rig.map.choose(Basemap::mapbox_satellite);
    REQUIRE(rig.toasts.rowCount({}) == 1);
    CHECK(toast_body(rig.toasts, 0)
              .startsWith(QStringLiteral("Mapbox needs your access token.")));
    // While it is up, it stays where it is, for its whole time again.
    int removed = 0;
    QObject::connect(&rig.toasts, &QAbstractItemModel::rowsRemoved,
                     [&removed] { ++removed; });
    rig.time.advance(mov::app::NotificationListModel::lifetime - 1s);
    rig.map.choose(Basemap::mapbox_streets);
    rig.time.advance(mov::app::NotificationListModel::lifetime - 1s);
    CHECK(rig.toasts.rowCount({}) == 1);
    CHECK(removed == 0);
    // The same row again.
    rig.toasts.dismiss(0);
    rig.map.choose(Basemap::mapbox_streets);
    REQUIRE(rig.toasts.rowCount({}) == 1);
    // Its action answers for the latest pick.
    rig.toasts.act(0, 0);
    CHECK(rig.store.current().preferences.basemap.basemap() == std::nullopt);
    CHECK(rig.toasts.rowCount({}) == 0);
    CHECK(rig.check.asked.empty());
  }

  SECTION("its other action asks for the settings, and keeps the pick") {
    int asked = 0;
    QObject::connect(&rig.map, &MapSettings::settingsRequested,
                     [&asked] { ++asked; });
    rig.toasts.act(0, 1);
    CHECK(asked == 1);
    CHECK(rig.store.current().preferences.basemap.basemap() == Basemap::mapbox);
    CHECK(rig.map.fallback());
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
  store_earlier(rig);
  rig.map.choose(Basemap::mapbox);
  REQUIRE(rig.settle_token(MapboxVerdict::rejected));
  CHECK(rig.map.shown() == Basemap::positron);
  REQUIRE(rig.toasts.rowCount({}) == 1);
  CHECK(toast_body(rig.toasts, 0)
            .startsWith(QStringLiteral("Mapbox refused your access token.")));

  // A Save under way leaves the toast up until its verdict.
  REQUIRE(rig.mapbox.save(QStringLiteral("pk.better")));
  CHECK(rig.mapbox.busy());
  CHECK(rig.toasts.rowCount({}) == 1);
  REQUIRE(rig.check.answer(MapboxVerdict::accepted));
  REQUIRE(mov::test::drive_until(
      [&rig] { return rig.map.shown() == Basemap::mapbox; }, 10s));
  CHECK(rig.toasts.rowCount({}) == 0);
}

TEST_CASE("a removal the keychain refuses says so, not that it is unread",
          "[app][map_settings]") {
  Rig rig;
  store_earlier(rig);
  rig.map.choose(Basemap::mapbox);
  REQUIRE(rig.settle_token());
  REQUIRE(rig.map.shown() == Basemap::mapbox);
  // The fallback file cannot be removed: a directory in its place.
  const auto file = rig.dir / "secrets" / "mapbox-token";
  std::filesystem::remove(file);
  std::filesystem::create_directories(file / "held");
  rig.mapbox.remove();
  REQUIRE(
      mov::test::drive_until([&rig] { return not rig.mapbox.busy(); }, 10s));
  REQUIRE(rig.mapbox.state() == MapboxSetting::State::NotRemoved);
  CHECK(rig.map.shown() == Basemap::positron);
  REQUIRE(rig.toasts.rowCount({}) == 1);
  CHECK(toast_body(rig.toasts, 0)
            .startsWith(QStringLiteral(
                "The map no longer uses your Mapbox access token")));
}

TEST_CASE("following the theme drops the user's pick", "[app][map_settings]") {
  Rig rig;
  rig.map.choose(Basemap::liberty);
  rig.map.followTheme();
  CHECK(rig.store.current().preferences.basemap.basemap() == std::nullopt);
  CHECK(rig.map.chosenIndex() == -1);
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
