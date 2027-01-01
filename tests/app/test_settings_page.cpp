// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Settings dialog's own values (mov/app/settings_page.hpp;
// docs/gui-design.md §4.10, §5.1): each menu's rows and choice, written to
// the settings; and the tile cache's Clear, which empties the map's cache at
// once through a TileCacheClearer (decision 103; ui's is tested in
// tests/ui/test_tile_cache_clearer.cpp).

#include <QObject>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <expected>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>

#include "catalog_test_support.hpp"
#include "fake_tile_cache_clearer.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/map_settings.hpp"
#include "mov/app/mapbox_setting.hpp"
#include "mov/app/mapbox_token_check.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/settings_page.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/test/fake_mapbox_check.hpp"
#include "mov/test/file_text.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/settings.hpp"

namespace {

using mov::app::SettingsPage;
namespace view = mov::view;
using namespace std::chrono_literals;

struct Rig {
  explicit Rig(const view::UserSettings& initial = {}) : settings{initial} {}

  const mov::test::ScratchDir dir;
  mov::app::SettingsStore settings;
  mov::app::Appearance appearance{settings};
  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::FakeMapboxCheck check;
  mov::app::SecretStore secrets{
      mov::app::SecretStoreOptions::files_only(dir / "secrets")};
  mov::app::MapboxSetting mapbox{secrets, check, time};
  mov::app::NotificationListModel toasts{time};
  mov::app::MapSettings map{{.settings = settings,
                             .appearance = appearance,
                             .mapbox = mapbox,
                             .toasts = toasts,
                             .timers = time},
                            dir / "map"};
  mov::test::FakeTileCacheClearer clearer;
  SettingsPage page{settings, map, clearer};

  [[nodiscard]] const view::Preferences& preferences() const {
    return settings.current().preferences;
  }
};

/// A file in the tile cache, as the map plugin leaves it.
std::filesystem::path fill_tile_cache(const std::filesystem::path& map_dir) {
  const std::filesystem::path dir = mov::app::tile_cache_dir(map_dir);
  std::filesystem::create_directories(dir);
  const std::filesystem::path db = dir / "cache.db";
  std::ofstream{db} << "tiles";
  return db;
}

}  // namespace

TEST_CASE("the basemap follows the theme or is one of the map's styles",
          "[app][settings_page]") {
  Rig rig;
  CHECK(rig.page.basemapNames().size() ==
        static_cast<qsizetype>(view::map_styles.size() + 1));
  CHECK(rig.page.basemapIndex() == 0);
  rig.page.chooseBasemap(3);
  CHECK(rig.preferences().basemap.basemap() == view::Basemap::liberty);
  CHECK(rig.page.basemapIndex() == 3);
  // One row for Satellite, with labels or without.
  rig.page.chooseBasemap(7);
  CHECK(rig.preferences().basemap.basemap() ==
        view::Basemap::mapbox_satellite_streets);
  CHECK(rig.page.basemapIndex() == 7);
  rig.page.chooseBasemap(0);
  CHECK(rig.preferences().basemap.basemap() == std::nullopt);
}

TEST_CASE("the tile cache's size is one of the presets, or the size in use",
          "[app][settings_page]") {
  Rig rig;
  CHECK(rig.page.tileCacheNames() ==
        QStringList{QStringLiteral("64 MiB"), QStringLiteral("256 MiB"),
                    QStringLiteral("512 MiB"), QStringLiteral("1 GiB"),
                    QStringLiteral("1.5 GiB"), QStringLiteral("2047 MiB")});
  CHECK(rig.page.tileCacheIndex() == 3);
  rig.page.chooseTileCache(0);
  CHECK(rig.preferences().tile_cache.mib() == 64);
  // The map took its size when it was made: a new one is the next start's.
  CHECK(rig.map.tileCacheSize() == QString::number(1024LL << 20));

  view::UserSettings odd;
  odd.preferences.tile_cache = *view::TileCacheMiB::make(100);
  const Rig by_hand{odd};
  CHECK(by_hand.page.tileCacheNames().at(1) == QStringLiteral("100 MiB"));
  CHECK(by_hand.page.tileCacheIndex() == 1);
}

TEST_CASE("the tolerance for a gauge beside a run is within its limits",
          "[app][settings_page]") {
  Rig rig;
  CHECK(rig.page.pairingTolerance() == 100);
  rig.page.typePairingTolerance(QStringLiteral("250"));
  CHECK(rig.preferences().pairing_tolerance.meters() == 250);
  rig.page.typePairingTolerance(QStringLiteral("0"));
  rig.page.typePairingTolerance(QStringLiteral("1e3"));
  CHECK(rig.page.pairingTolerance() == 250);
}

TEST_CASE("the tile cache's Clear empties the map's cache at once",
          "[app][settings_page]") {
  Rig rig;
  int changed = 0;
  QObject::connect(&rig.page, &SettingsPage::tileCacheClearChanged,
                   [&changed] { ++changed; });
  CHECK(rig.page.tileCacheClear() == SettingsPage::TileCacheClear::Idle);
  rig.page.clearTileCache();
  CHECK(rig.page.tileCacheClear() == SettingsPage::TileCacheClear::Clearing);
  // The map's own cache: the plugin's directory and size.
  REQUIRE(rig.clearer.asked.size() == 1);
  CHECK(rig.clearer.asked[0].directory == rig.map.tileCacheDirectory());
  CHECK(QString::number(rig.clearer.asked[0].bytes) == rig.map.tileCacheSize());
  // A second Clear while one runs asks nothing more.
  rig.page.clearTileCache();
  CHECK(rig.clearer.asked.size() == 1);
  SECTION("done") {
    REQUIRE(rig.clearer.finish());
    CHECK(rig.page.tileCacheClear() == SettingsPage::TileCacheClear::Cleared);
    // Cleared again: asked again.
    rig.page.clearTileCache();
    CHECK(rig.clearer.asked.size() == 2);
    CHECK(changed == 3);
  }
  SECTION("failed") {
    REQUIRE(rig.clearer.finish(std::unexpected{mov::app::TileCacheClearFailure{
        .reason = QStringLiteral("database is locked")}}));
    CHECK(rig.page.tileCacheClear() == SettingsPage::TileCacheClear::Failed);
    CHECK(changed == 2);
  }
  // Nothing is left for the next start.
  CHECK(rig.settings.current() == view::UserSettings{});
}

TEST_CASE("a start ignores G12's leftover Clear mark",
          "[app][settings_page][migration]") {
  const mov::test::ScratchDir dir;
  const std::filesystem::path db = fill_tile_cache(dir / "map");
  std::ofstream{dir / "settings.ini"}
      << "[state]\ntileCacheClearPending=true\nfirstRunDismissed=true\n";
  auto options = mov::app::AppServicesOptions::in_directory(dir.path());
  options.transport = [] {
    return std::make_unique<mov::test::providers::FakeTransport>(
        [](const mov::test::providers::HttpRequest&) {
          return mov::test::providers::FakeResponse{
              .when = mov::test::providers::Hang{}};
        });
  };
  const auto file_text = [&dir] {
    return mov::test::file_text(dir / "settings.ini");
  };
  {
    mov::app::AppServices services{std::move(options)};
    CHECK(services.settings_report().clean());
    CHECK(services.settings_store().current().remembered.first_run_dismissed);
    // The cache stays: the mark is no longer a request.
    CHECK(std::filesystem::exists(db));
    // The next write takes the key out of the file.
    services.settings_store().update([](view::UserSettings& settings) {
      settings.remembered.side_panel_open = true;
    });
    CHECK(mov::test::drive_until(
        [&file_text] {
          return file_text().find("sidePanelOpen=true") != std::string::npos;
        },
        10s));
  }
  CHECK(file_text().find("tileCacheClearPending") == std::string::npos);
  CHECK(std::filesystem::exists(db));
}
