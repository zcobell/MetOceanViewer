// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// app's types as QML sees them: registered by ui with QML_FOREIGN
// (src/ui/qml_types/app_types.hpp) from app's metatypes
// (docs/gui-design.md §3.2).

#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <vector>

#include "mov/app/app_state.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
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
  mov::app::AppState state{{.clock = time,
                            .timer_source = time,
                            .settings_report = report,
                            .settings_store = store,
                            .settings_writer = writer}};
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
  CHECK(probe.property("appearance").value<QObject*>() == state.appearance());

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
