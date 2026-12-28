// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// app's types as QML sees them: registered by ui with QML_FOREIGN
// (src/ui/qml_types/app_types.hpp) from app's metatypes
// (docs/gui-design.md §3.2).

#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

#include "mov/app/app_state.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/catalog_startup.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/mapbox_setting.hpp"
#include "mov/app/mapbox_token_check.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/qnam_transport.hpp"
#include "mov/providers/update_check.hpp"
#include "mov/test/fake_mapbox_check.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/maplibre_tile_cache.hpp"
#include "mov/view/settings.hpp"
#include "point_sink.hpp"

using mov::app::GeoPoint;
using mov::test::QuickHarness;
using mov::test::require_loaded;

namespace {

// 2026-12-15T00:00:00Z
constexpr mov::core::Time start{std::chrono::sys_days{
    std::chrono::year{2026} / std::chrono::December / 15}};

}  // namespace

TEST_CASE("QML takes an AppState and app's value type", "[ui][qml_types]") {
  mov::test::ManualTime time{start};
  const mov::test::ScratchDir dir;
  const mov::app::SettingsReport report{};
  mov::app::SettingsStore store{mov::view::UserSettings{}};
  const mov::app::SettingsWriter writer{store, time, dir / "settings.ini",
                                        mov::view::UserSettings{}};
  // Never asked: the startup is not started.
  mov::providers::Network network{
      mov::providers::NetworkOptions{},
      std::make_unique<mov::providers::QnamTransport>()};
  mov::providers::CatalogStore catalogs{network, dir / "stations"};
  mov::test::providers::DataProviderSet providers{network};
  mov::providers::UpdateCheck update_check{network};
  const mov::app::SecretStore secrets{
      mov::app::SecretStoreOptions::files_only(dir / "secrets")};
  mov::test::FakeMapboxCheck mapbox_check;
  const mov::test::FakeZones zones{{"UTC"}};
  const std::filesystem::path map_cache_dir = dir / "map";
  mov::ui::MapLibreTileCacheClearer clearer;
  mov::app::NetcdfQueue netcdf;
  QThreadPool image_pool;
  mov::app::AppState state{{.clock = time,
                            .timer_source = time,
                            .chart_timers = time,
                            .zones = zones,
                            .settings_report = report,
                            .settings_store = store,
                            .settings_writer = writer,
                            .catalogs = catalogs,
                            .map_cache_dir = map_cache_dir,
                            .tile_cache_clearer = clearer,
                            .network = network,
                            .providers = providers.refs(),
                            .usgs_key_step = mov::app::no_usgs_key,
                            .update_check = update_check,
                            .secrets = secrets,
                            .mapbox_check = mapbox_check,
                            .netcdf = netcdf,
                            .image_page = {},
                            .image_pool = image_pool,
                            .home_country = std::nullopt}};
  mov::test::PointSink sink;
  QuickHarness harness;
  QObject& probe = require_loaded(
      harness.load(QStringLiteral("MetOceanViewerTests"),
                   QStringLiteral("ForeignTypesProbe"),
                   {{QStringLiteral("appState"),
                     QVariant::fromValue(static_cast<QObject*>(&state))},
                    {QStringLiteral("sink"),
                     QVariant::fromValue(static_cast<QObject*>(&sink))}}));

  CHECK(probe.property("appState").value<QObject*>() == &state);
  CHECK(probe.property("notifications").value<QObject*>() ==
        state.notifications());
  CHECK(probe.property("stationLayers").value<QObject*>() ==
        state.stationLayers());
  CHECK(probe.property("networkRows").value<QObject*>() ==
        state.stationLayers()->network_tree());
  CHECK(probe.property("usgsSource").value<QObject*>() ==
        &state.stationLayers()->source<mov::core::provider::Usgs>());
  CHECK(probe.property("noSuchSource").toBool());
  CHECK(probe.property("mapCamera").value<QObject*>() == state.mapCamera());
  CHECK(probe.property("mapScale").value<QObject*>() == state.mapScale());
  CHECK(probe.property("mapSettings").value<QObject*>() == state.mapSettings());
  // Positron, the light theme's basemap, is map type 0.
  CHECK(probe.property("basemap").toInt() == 0);
  CHECK(probe.property("mapbox").value<QObject*>() == state.mapbox());
  CHECK(probe.property("mapboxUnread").toBool());
  CHECK(probe.property("selection").value<QObject*>() == state.selection());
  CHECK(probe.property("shiftForm").value<QObject*>() == state.shiftForm());
  CHECK(probe.property("unitsForm").value<QObject*>() == state.unitsForm());
  CHECK(probe.property("noForms").toBool());
  CHECK(probe.property("query").value<QObject*>() == state.query());
  CHECK(probe.property("rangeNames").toStringList() ==
        QStringList{
            QStringLiteral("Last 24 hours"), QStringLiteral("Last 3 days"),
            QStringLiteral("Last 5 days"), QStringLiteral("Last 30 days"),
            QStringLiteral("Custom range")});
  // The menus are list models QML sees as MenuListModel.
  CHECK(probe.property("productMenuTotal").toInt() == 0);
  CHECK(probe.property("comparePanel").value<QObject*>() ==
        state.comparePanel());
  CHECK(probe.property("compareCount").toString() == "0 of 6");
  CHECK(probe.property("details").value<QObject*>() == state.details());
  // Nothing is selected: Empty.
  CHECK(probe.property("detailsEmpty").toBool());
  CHECK(probe.property("nothingFailed").toBool());
  CHECK(probe.property("series").value<QObject*>() ==
        state.details()->series());
  CHECK(probe.property("stats").value<QObject*>() == state.details()->stats());
  CHECK(probe.property("catalogRefresher").value<QObject*>() ==
        state.catalogRefresher());
  CHECK(not probe.property("selectionActive").toBool());
  CHECK(probe.property("mapPointer").value<QObject*>() == state.mapPointer());
  CHECK(not probe.property("overStation").toBool());
  CHECK(probe.property("mapMarks").value<QObject*>() == state.mapMarks());
  CHECK(not probe.property("selectedMarkShown").toBool());
  CHECK(not probe.property("fliesOut").toBool());
  CHECK(probe.property("trialOfList").toBool());
  CHECK(not probe.property("refreshing").toBool());
  CHECK(probe.property("firstRun").value<QObject*>() == state.firstRun());
  CHECK(probe.property("firstRunShown").toBool());
  CHECK(probe.property("favorites").value<QObject*>() == state.favorites());
  CHECK_FALSE(probe.property("selectedIsFavorite").toBool());
  CHECK(probe.property("stationSearch").value<QObject*>() ==
        state.stationSearch());
  CHECK(probe.property("stationRows").value<QObject*>() ==
        state.stationSearch()->rows());
  CHECK(probe.property("appearance").value<QObject*>() == state.appearance());

  SECTION("a viewBox, written in QML as an object, reaches the camera") {
    REQUIRE(QMetaObject::invokeMethod(
        &probe, "showView", Q_ARG(double, 31.0), Q_ARG(double, -90.0),
        Q_ARG(double, 29.0), Q_ARG(double, -84.0), Q_ARG(double, 1600.0),
        Q_ARG(double, 1000.0)));
    const auto& view = state.mapCamera()->current();
    const auto pensacola =
        mov::core::Location::make({.lat = 30.4, .lon = -87.2});
    REQUIRE(pensacola.has_value());
    CHECK((view.has_value() and
           view->box.contains(mov::core::to_mercator(*pensacola))));
  }

  SECTION("Compare mode, set from QML") {
    CHECK_FALSE(probe.property("comparing").toBool());
    REQUIRE(QMetaObject::invokeMethod(&probe, "compare"));
    CHECK(state.comparePanel()->comparing());
    CHECK(probe.property("comparing").toBool());
  }

  SECTION("Appearance and its Theme enum") {
    CHECK(probe.property("followsSystem").toBool());
    CHECK_FALSE(probe.property("dark").toBool());
    REQUIRE(QMetaObject::invokeMethod(&probe, "chooseDark"));
    CHECK(state.appearance()->theme() == mov::app::Appearance::Theme::Dark);
    CHECK(store.current().preferences.theme ==
          mov::view::ThemePreference::dark);
    CHECK(probe.property("dark").toBool());
    CHECK_FALSE(probe.property("followsSystem").toBool());
  }

  SECTION("a geoPoint property, written in QML as an object") {
    const QVariant home = probe.property("home");
    CHECK(home.metaType() == QMetaType::fromType<GeoPoint>());
    CHECK(home.value<GeoPoint>() == GeoPoint{.lat = 34.0, .lon = -83.5});
    CHECK(probe.property("homeLatitude").toDouble() == 34.0);
  }

  SECTION("written from JavaScript, read in C++, and the other way") {
    REQUIRE(QMetaObject::invokeMethod(&probe, "moveHome", Q_ARG(double, 29.25),
                                      Q_ARG(double, -89.5)));
    CHECK(probe.property("home").value<GeoPoint>() ==
          GeoPoint{.lat = 29.25, .lon = -89.5});
    REQUIRE(probe.setProperty(
        "home", QVariant::fromValue(GeoPoint{.lat = -1.0, .lon = 2.0})));
    CHECK(probe.property("homeLatitude").toDouble() == -1.0);
  }

  SECTION("a JavaScript object passed to a C++ method taking a GeoPoint") {
    REQUIRE(QMetaObject::invokeMethod(&probe, "tap", Q_ARG(double, 12.5),
                                      Q_ARG(double, -45.0)));
    REQUIRE(QMetaObject::invokeMethod(&probe, "tapLatitudeOnly",
                                      Q_ARG(double, 7.0)));
    CHECK(sink.taps() == std::vector{GeoPoint{.lat = 12.5, .lon = -45.0},
                                     GeoPoint{.lat = 7.0, .lon = 0.0}});
  }
}

TEST_CASE("QML cannot create an AppState", "[ui][qml_types]") {
  QuickHarness harness;
  const auto loaded =
      harness.load_source("import MetOceanViewer\nAppState {}\n");
  REQUIRE_FALSE(loaded.has_value());
  INFO(loaded.error().toStdString());
  CHECK(loaded.error().contains(QStringLiteral("Created by the composition")));
}
