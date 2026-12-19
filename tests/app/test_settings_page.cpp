// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Settings dialog's own values (mov/app/settings_page.hpp;
// docs/gui-design.md §4.10, §5.1): each menu's rows and choice, written to
// the settings; and the tile cache's Clear, which takes effect at the next
// start (clear_marked_tile_cache, run as AppServices reads the file).

#include <QObject>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>

#include "mov/app/app_services.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/map_settings.hpp"
#include "mov/app/settings_page.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/display.hpp"
#include "mov/view/settings.hpp"

namespace {

using mov::app::SettingsPage;
namespace view = mov::view;
using namespace std::chrono_literals;

struct Rig {
  explicit Rig(const view::UserSettings& initial = {}) : settings{initial} {}

  const mov::test::ScratchDir dir;
  mov::test::FakeZones zones{{"UTC", "America/Chicago"}};
  mov::app::SettingsStore settings;
  mov::app::Appearance appearance{settings};
  mov::app::MapSettings map{settings, appearance, dir / "map"};
  SettingsPage page{settings, map, zones};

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

TEST_CASE("the default units are chosen from the menu",
          "[app][settings_page]") {
  Rig rig;
  CHECK(rig.page.unitNames() ==
        QStringList{QStringLiteral("Metric"), QStringLiteral("English")});
  CHECK(rig.page.unitIndex() == 0);
  rig.page.chooseUnits(1);
  CHECK(rig.preferences().display.units == mov::core::UnitSystem::english);
  CHECK(rig.page.unitIndex() == 1);
  rig.page.chooseUnits(2);  // no such row
  CHECK(rig.preferences().display.units == mov::core::UnitSystem::english);
}

TEST_CASE("the default display zone is chosen from the platform's zones",
          "[app][settings_page]") {
  Rig rig;
  CHECK(rig.page.zoneIndex() == 0);  // the system's, alone at first
  rig.zones.release();
  REQUIRE(mov::test::drive_until(
      [&rig] { return rig.page.zoneNames().size() > 1; }, 10s));
  const QStringList names = rig.page.zoneNames();
  const auto chicago = names.indexOf(QStringLiteral("America/Chicago"));
  REQUIRE(chicago > 0);
  rig.page.chooseZone(static_cast<int>(chicago));
  CHECK(rig.preferences().display.zone ==
        view::DisplayZone{*view::ZoneId::make("America/Chicago")});
  CHECK(rig.page.zoneIndex() == chicago);
  rig.page.chooseZone(-1);
  CHECK(rig.page.zoneIndex() == chicago);
}

TEST_CASE("the zone menu is rebuilt only when it lacks the stored zone",
          "[app][settings_page]") {
  Rig rig;
  rig.zones.release();
  REQUIRE(mov::test::drive_until(
      [&rig] { return rig.page.zoneNames().size() > 1; }, 10s));
  int rebuilt = 0;
  QObject::connect(&rig.page, &SettingsPage::zonesChanged,
                   [&rebuilt] { ++rebuilt; });
  // Another setting: the menu stays.
  rig.settings.update(
      [](view::UserSettings& s) { s.preferences.updates_enabled = false; });
  CHECK(rebuilt == 0);
  // A zone the platform does not list (written elsewhere): added.
  const view::DisplayZone elsewhere{*view::ZoneId::make("Asia/Tokyo")};
  rig.settings.update([&elsewhere](view::UserSettings& s) {
    s.preferences.display.zone = elsewhere;
  });
  CHECK(rebuilt == 1);
  CHECK(rig.page.zoneNames().contains(QStringLiteral("Asia/Tokyo")));
  CHECK(rig.page.zoneNames().at(rig.page.zoneIndex()) ==
        QStringLiteral("Asia/Tokyo"));
}

TEST_CASE("the basemap follows the theme or is one of the table's",
          "[app][settings_page]") {
  Rig rig;
  CHECK(rig.page.basemapNames().size() ==
        static_cast<qsizetype>(view::basemap_table.size() + 1));
  CHECK(rig.page.basemapIndex() == 0);
  rig.page.chooseBasemap(3);
  CHECK(rig.preferences().basemap == view::basemap_table[2].basemap);
  CHECK(rig.page.basemapIndex() == 3);
  rig.page.chooseBasemap(0);
  CHECK(rig.preferences().basemap == std::nullopt);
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

TEST_CASE("the tile cache's Clear waits for the next start",
          "[app][settings_page]") {
  Rig rig;
  const std::filesystem::path db = fill_tile_cache(rig.dir / "map");
  CHECK_FALSE(rig.page.tileCacheClearPending());
  rig.page.clearTileCache();
  CHECK(rig.page.tileCacheClearPending());
  CHECK(rig.settings.current().remembered.tile_cache_clear_pending);
  // Not now: the map has the cache open.
  CHECK(std::filesystem::exists(db));
}

TEST_CASE("a start clears a marked tile cache and the mark",
          "[app][settings_page]") {
  const mov::test::ScratchDir dir;
  const std::filesystem::path db = fill_tile_cache(dir / "map");
  view::UserSettings marked;
  SECTION("not marked: kept") {
    const auto out = mov::app::clear_marked_tile_cache(marked, dir / "map");
    CHECK(out == marked);
    CHECK(std::filesystem::exists(db));
  }
  SECTION("marked: removed, and the mark with it") {
    marked.remembered.tile_cache_clear_pending = true;
    const auto out = mov::app::clear_marked_tile_cache(marked, dir / "map");
    CHECK_FALSE(out.remembered.tile_cache_clear_pending);
    CHECK_FALSE(std::filesystem::exists(mov::app::tile_cache_dir(dir / "map")));
    // Only the tile cache: the map's directory stays.
    CHECK(std::filesystem::exists(dir / "map"));
  }
  SECTION("marked, nothing there: the mark goes") {
    marked.remembered.tile_cache_clear_pending = true;
    const auto out =
        mov::app::clear_marked_tile_cache(marked, dir / "elsewhere");
    CHECK_FALSE(out.remembered.tile_cache_clear_pending);
  }
}

TEST_CASE("AppServices clears a marked tile cache as it starts",
          "[app][settings_page]") {
  const mov::test::ScratchDir dir;
  const std::filesystem::path db = fill_tile_cache(dir / "map");
  std::ofstream{dir / "settings.ini"}
      << "[state]\ntileCacheClearPending=true\n";
  auto options = mov::app::AppServicesOptions::in_directory(dir.path());
  options.transport = [] {
    return std::make_unique<mov::test::providers::FakeTransport>(
        [](const mov::test::providers::HttpRequest&) {
          return mov::test::providers::FakeResponse{
              .when = mov::test::providers::Hang{}};
        });
  };
  const auto file_text = [&dir] {
    std::ifstream file{dir / "settings.ini"};
    return std::string{std::istreambuf_iterator<char>{file}, {}};
  };
  mov::app::AppServices services{std::move(options)};
  CHECK_FALSE(std::filesystem::exists(db));
  CHECK_FALSE(
      services.settings_store().current().remembered.tile_cache_clear_pending);
  // The mark leaves the file at once, not at quit: a crash now does not
  // clear the cache again at the next start.
  CHECK(mov::test::drive_until(
      [&file_text] {
        return file_text().find("tileCacheClearPending=false") !=
               std::string::npos;
      },
      10s));
}
