// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// MapScale (docs/gui-design.md §5.6): the bar of the map's measure in the
// session's units, following a change of units, and no bar for a measure
// that is no distance.

#include <QObject>
#include <QString>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <limits>

#include "mov/app/map_scale.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/view/display.hpp"
#include "mov/view/settings.hpp"

namespace {

using mov::app::MapScale;

struct Rig {
  mov::test::ManualTime time{mov::core::Time{std::chrono::sys_days{
      std::chrono::year{2026} / std::chrono::December / 15}}};
  mov::test::FakeZones zones{{"UTC"}};
  mov::app::Selection selection;
  mov::app::StationLayers layers;
  mov::app::SettingsStore settings{mov::view::UserSettings{}};
  mov::app::Query query{selection, layers, time, zones, settings};
  MapScale scale{query};
  int changes = 0;

  Rig() {
    QObject::connect(&scale, &MapScale::changed, &scale, [this] { ++changes; });
  }

  void choose(mov::core::UnitSystem units) {
    query.chooseUnits(static_cast<int>(mov::view::unit_row(units)));
  }
};

}  // namespace

TEST_CASE("no scale bar before the map measures", "[app][map_scale]") {
  const Rig rig;
  CHECK_FALSE(rig.scale.shown());
  CHECK(rig.scale.barWidth() == 0.0);
  CHECK(rig.scale.label().isEmpty());
}

TEST_CASE("the scale bar of the map's measure", "[app][map_scale]") {
  Rig rig;
  // 378 km across 120 px: 200 km, 63.4 px.
  rig.scale.measure(378'403.36, 120);
  CHECK(rig.scale.shown());
  CHECK(rig.scale.label() == QStringLiteral("200 km"));
  CHECK(rig.scale.barWidth() == Catch::Approx(120.0 * 200'000 / 378'403.36));
  CHECK(rig.changes == 1);

  SECTION("the same bar again says nothing") {
    rig.scale.measure(378'000, 120);
    CHECK(rig.scale.label() == QStringLiteral("200 km"));
    CHECK(rig.changes == 2);  // a new length
    rig.scale.measure(378'000, 120);
    CHECK(rig.changes == 2);
  }

  SECTION("English units: miles, without a new measure") {
    rig.choose(mov::core::UnitSystem::english);
    CHECK(rig.scale.label() == QStringLiteral("200 mi"));
    CHECK(rig.scale.barWidth() ==
          Catch::Approx(120.0 * 200 * 1609.344 / 378'403.36));
    CHECK(rig.changes == 2);
    // Zoomed in to 103 m: feet.
    rig.scale.measure(103.43, 120);
    CHECK(rig.scale.label() == QStringLiteral("200 ft"));
    rig.choose(mov::core::UnitSystem::metric);
    CHECK(rig.scale.label() == QStringLiteral("100 m"));
  }

  SECTION("an end off the map: no bar") {
    rig.scale.measure(std::numeric_limits<double>::quiet_NaN(), 120);
    CHECK_FALSE(rig.scale.shown());
    CHECK(rig.scale.label().isEmpty());
    CHECK(rig.scale.barWidth() == 0.0);
    CHECK(rig.changes == 2);
    rig.scale.measure(5'000, -1);
    CHECK_FALSE(rig.scale.shown());
    rig.scale.measure(5'000, 120);
    CHECK(rig.scale.label() == QStringLiteral("5 km"));
  }
}
