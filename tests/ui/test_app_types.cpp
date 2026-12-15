// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// app's types as QML sees them: registered by ui with QML_FOREIGN
// (src/ui/qml_types/app_types.hpp) from app's metatypes
// (docs/gui-design.md §3.2), and the composition that hands AppState to QML.

#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

#include "mov/app/app_state.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/ui/application.hpp"

using mov::app::GeoPoint;
using mov::test::QuickHarness;

TEST_CASE("QML takes an AppState and writes geoPoints as objects",
          "[ui][qml_types]") {
  mov::app::AppState state;
  QuickHarness harness;
  const auto loaded =
      harness.load(QStringLiteral("MetOceanViewerTests"),
                   QStringLiteral("ForeignTypesProbe"),
                   {{QStringLiteral("appState"),
                     QVariant::fromValue(static_cast<QObject*>(&state))}});
  INFO((loaded ? QString{} : loaded.error()).toStdString());
  REQUIRE(loaded.has_value());
  QObject& probe = **loaded;

  CHECK(probe.property("appState").value<QObject*>() == &state);
  // ({lat: 34.0, lon: -83.5}) arrives as the C++ value type.
  const QVariant home = probe.property("home");
  CHECK(home.metaType() == QMetaType::fromType<GeoPoint>());
  CHECK(home.value<GeoPoint>() == GeoPoint{.lat = 34.0, .lon = -83.5});
  CHECK(probe.property("homeLatitude").toDouble() == 34.0);

  // Written from JavaScript, read in C++; and the other way.
  REQUIRE(QMetaObject::invokeMethod(&probe, "moveHome", Q_ARG(double, 29.25),
                                    Q_ARG(double, -89.5)));
  CHECK(probe.property("home").value<GeoPoint>() ==
        GeoPoint{.lat = 29.25, .lon = -89.5});
  REQUIRE(probe.setProperty(
      "home", QVariant::fromValue(GeoPoint{.lat = -1.0, .lon = 2.0})));
  CHECK(probe.property("homeLatitude").toDouble() == -1.0);
  CHECK(harness.warnings().isEmpty());
}

TEST_CASE("QML cannot create an AppState", "[ui][qml_types]") {
  QuickHarness harness;
  const auto loaded = harness.load_data("import MetOceanViewer\nAppState {}\n");
  REQUIRE_FALSE(loaded.has_value());
  INFO(loaded.error().toStdString());
  CHECK(loaded.error().contains(QStringLiteral("Created by the composition")));
}

// docs/gui-design.md §4.1: the engine goes first, so no QML object outlives
// the view-models it refers to; then AppState; then AppServices (members
// declared in that order, mov/ui/application.hpp).
TEST_CASE("The composition destroys the engine before the state",
          "[ui][composition]") {
  std::vector<std::string> destroyed;
  {
    mov::ui::Composition composition;
    QObject::connect(&composition.engine(), &QObject::destroyed,
                     [&destroyed] { destroyed.emplace_back("engine"); });
    QObject::connect(&composition.state(), &QObject::destroyed,
                     [&destroyed] { destroyed.emplace_back("state"); });
  }
  CHECK(destroyed == std::vector<std::string>{"engine", "state"});
}
