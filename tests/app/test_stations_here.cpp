// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The stations that lie on each other (docs/gui-design.md §5.3, §5.5, decision
// 154): which taps show them (MapPointer), what the list and the fly-out hold
// and do (StationsHere, StationChoices), when they close, and what the selected
// station's mark says of them (MapMarks).

#include <QObject>
#include <QPointF>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <numbers>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

#include "catalog_test_support.hpp"
#include "map_pointer_rig.hpp"
#include "mov/app/also_here.hpp"
#include "mov/app/chart_color.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/map_marks.hpp"
#include "mov/app/map_pointer.hpp"
#include "mov/app/overlap_trial.hpp"
#include "mov/app/station_choices.hpp"
#include "mov/app/stations_here.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/test/map_view.hpp"
#include "mov/view/mark_ref.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

namespace {

using mov::app::MapPointer;
using mov::app::OverlapTrial;
using mov::app::StationChoices;
using mov::test::app::Coops;
using mov::test::app::Ndbc;
using mov::test::app::pensacola;
using mov::test::app::ref;
using Press = mov::app::MapPointer::Press;
using ST = mov::core::StationType;

constexpr double pixel = 360.0 / 131072.0;  // of longitude, at gulf_view

/// Pensacola's gauge with NOAA's second record of it (PCLF1) 2 px east and a
/// buoy (PNSB1) 3.5 px west: each lies on the gauge, but not on each other.
struct CrowdedRig : mov::test::app::PointerRig {
  CrowdedRig() {
    install_ndbc(R"({"id":"PCLF1","name":"8729840 - Pensacola, FL","lon":)" +
                 std::to_string(pensacola.lon() + (2 * pixel)) +
                 R"(,"lat":30.4044,"ndbc":{"platform_type":"fixed"}},)"
                 R"({"id":"PNSB1","name":"Pensacola buoy","lon":)" +
                 std::to_string(pensacola.lon() - (3.5 * pixel)) +
                 R"(,"lat":30.4044,"ndbc":{"platform_type":"buoy"}})");
    layers.set_shown(layers.shown() | mov::core::TypeSet{ST::ndbc_fixed});
    show();
  }
  void install_ndbc(const std::string& stations) {
    layers.install<Ndbc>(
        mov::test::app::layer_of<Ndbc>(mov::test::app::catalog_of<Ndbc>(
            mov::test::app::catalog_text("ndbc", stations))));
  }

  /// A tap on the gauge's centre, where it is the topmost of the three.
  void tap(int modifiers = Qt::NoModifier, Press press = Press::Plain,
           int count = 1) {
    pointer.tapAt(pixel_of(pensacola), modifiers, press, count);
  }
  [[nodiscard]] QVariant shown(int row, int role) {
    const StationChoices& rows = *here.rows();
    return rows.data(rows.index(row, 0), role);
  }
  [[nodiscard]] std::vector<QString> names() {
    return mov::core::to_vector(
        std::views::iota(0, here.rows()->count()) |
        std::views::transform([this](int row) {
          return shown(row, StationChoices::NameRole).toString();
        }));
  }
};

mov::view::StationRef gauge() { return ref<Coops>("8729840"); }
mov::view::StationRef twin() { return ref<Ndbc>("PCLF1"); }
mov::view::StationRef buoy() { return ref<Ndbc>("PNSB1"); }

}  // namespace

TEST_CASE("the first tap selects the topmost station, the second shows them",
          "[app][pointer][here]") {
  CrowdedRig rig;
  int taps = 0;
  QObject::connect(&rig.pointer, &MapPointer::stationTapped, &rig.pointer,
                   [&] { ++taps; });
  rig.tap();
  CHECK(rig.selection.station() == gauge());
  CHECK_FALSE(rig.here.isOpen());
  CHECK(taps == 1);

  rig.tap();
  CHECK(rig.here.isOpen());
  CHECK(rig.here.aroundSelected());
  CHECK(rig.selection.station() == gauge());
  CHECK(taps == 1);  // it picked nothing
  // By layer, then by name.
  CHECK(rig.names() ==
        std::vector<QString>{QStringLiteral("Pensacola"),
                             QStringLiteral("8729840 - Pensacola, FL"),
                             QStringLiteral("Pensacola buoy")});
  CHECK(rig.here.rows()->selectedRow() == 0);

  // The press of the next tap closes them, and the tap does nothing more.
  rig.here.close();
  rig.tap(Qt::NoModifier, Press::ClosedStations);
  CHECK_FALSE(rig.here.isOpen());
  CHECK(rig.selection.station() == gauge());
  // Another popover's press is not that: they open.
  rig.tap(Qt::NoModifier, Press::ClosedPopup);
  CHECK(rig.here.isOpen());
}

TEST_CASE("the list is the selected station's, wherever on it the tap was",
          "[app][pointer][here]") {
  CrowdedRig rig;
  rig.selection.select(twin());
  // The gauge is picked, on whose marker three lie; on the twin's, two.
  rig.tap();
  CHECK(rig.here.isOpen());
  CHECK(rig.here.rows()->count() == 2);
  CHECK(rig.here.rows()->selectedRow() == 1);
  CHECK(rig.marks.selected().more == 1);
}

TEST_CASE("a tap elsewhere selects, also when its press closed the stations",
          "[app][pointer][here]") {
  CrowdedRig rig;
  rig.tap();
  rig.tap();
  REQUIRE(rig.here.isOpen());
  rig.here.close();
  const auto dauphin = mov::test::location(30.25, -88.075);
  rig.pointer.tapAt(CrowdedRig::pixel_of(dauphin), Qt::NoModifier,
                    Press::ClosedStations);
  CHECK(rig.selection.station() == ref<Coops>("8735180"));
  // Alone there: one more tap shows nothing.
  rig.pointer.tapAt(CrowdedRig::pixel_of(dauphin));
  CHECK_FALSE(rig.here.isOpen());
  // Nor does such a tap on empty map clear the selection.
  rig.pointer.tapAt({1, 1}, Qt::NoModifier, Press::ClosedStations);
  CHECK(rig.selection.active());
}

TEST_CASE("a double click neither opens the stations nor closes them again",
          "[app][pointer][here]") {
  CrowdedRig rig;
  rig.tap();
  rig.tap(Qt::NoModifier, Press::Plain, 2);
  CHECK(rig.selection.station() == gauge());
  CHECK_FALSE(rig.here.isOpen());
  // On the selected station, the first of the two opens them, the press of the
  // second closes them, and its tap brings them back.
  rig.tap();
  REQUIRE(rig.here.isOpen());
  rig.here.close();
  rig.tap(Qt::NoModifier, Press::ClosedStations, 2);
  CHECK(rig.here.isOpen());
}

TEST_CASE("Shift compares the topmost, then shows the stations",
          "[app][pointer][here]") {
  CrowdedRig rig;
  rig.tap(Qt::ShiftModifier);
  CHECK(rig.compared.slot_of(gauge()).has_value());
  CHECK_FALSE(rig.here.isOpen());

  rig.tap(Qt::ShiftModifier);
  CHECK(rig.here.isOpen());
  CHECK_FALSE(rig.here.aroundSelected());
  CHECK(rig.here.rows()->selectedRow() == -1);
  CHECK(rig.compared.slot_of(gauge()).has_value());

  // Each row adds its station or takes it out, and they stay open.
  rig.here.toggleCompared(1);
  CHECK(rig.compared.slot_of(twin()).has_value());
  rig.here.toggleCompared(0);
  CHECK_FALSE(rig.compared.slot_of(gauge()).has_value());
  CHECK(rig.here.isOpen());
  using mov::app::ChartColor;
  CHECK(rig.shown(1, StationChoices::MarkRole).value<ChartColor>().letter() ==
        QStringLiteral("B"));
  CHECK_FALSE(
      rig.shown(0, StationChoices::MarkRole).value<ChartColor>().has_letter());
  CHECK_FALSE(rig.selection.active());
}

TEST_CASE("on the first click, every tap shows the stations and selects none",
          "[app][pointer][here]") {
  CrowdedRig rig;
  rig.trial.setOpensOn(OverlapTrial::OpensOn::FirstClick);
  rig.tap();
  CHECK(rig.here.isOpen());
  CHECK_FALSE(rig.selection.active());
  CHECK_FALSE(rig.here.aroundSelected());
  rig.here.choose(2);
  CHECK(rig.selection.station() == buoy());
  CHECK_FALSE(rig.here.isOpen());
  // Shift too, before one of them is compared.
  rig.tap(Qt::ShiftModifier);
  CHECK(rig.here.isOpen());
  CHECK_FALSE(rig.compared.slot_of(gauge()).has_value());
  rig.here.close();
  // A station alone is selected as ever.
  rig.pointer.tapAt(CrowdedRig::pixel_of(mov::test::location(30.25, -88.075)));
  CHECK(rig.selection.station() == ref<Coops>("8735180"));
}

// The letter names one station, whatever else lies here (docs/chart-design.md
// §7.3).
TEST_CASE("a tap on a compared station's letter means that station",
          "[app][pointer][here]") {
  CrowdedRig rig;
  rig.trial.setOpensOn(GENERATE(OverlapTrial::OpensOn::SecondClick,
                                OverlapTrial::OpensOn::FirstClick));
  rig.compared.add(gauge());
  // Style zoom 8: the letter's centre is 14 px from the station.
  const double out = 14 / std::numbers::sqrt2;
  const QPointF letter = CrowdedRig::pixel_of(pensacola) + QPointF{out, -out};
  rig.selection.select(twin());
  rig.pointer.tapAt(letter);
  CHECK_FALSE(rig.here.isOpen());
  CHECK(rig.selection.station() == gauge());

  // Also when its press closed them.
  rig.selection.select(twin());
  rig.tap();
  REQUIRE(rig.here.isOpen());
  rig.here.close();
  rig.pointer.tapAt(letter, Qt::NoModifier, Press::ClosedStations);
  CHECK_FALSE(rig.here.isOpen());
  CHECK(rig.selection.station() == gauge());

  // With Shift it goes out of the comparison.
  rig.pointer.tapAt(letter, Qt::ShiftModifier);
  CHECK_FALSE(rig.here.isOpen());
  CHECK_FALSE(rig.compared.slot_of(gauge()).has_value());
}

TEST_CASE("choosing a station selects it in place and closes", "[app][here]") {
  CrowdedRig rig;
  rig.tap();
  rig.tap();
  int chosen = 0;
  QObject::connect(&rig.here, &mov::app::StationsHere::chosen, &rig.here, [&] {
    ++chosen;
    // As for a tap: the marks are the chosen station's already.
    CHECK(rig.marks.selected().name ==
          QStringLiteral("8729840 - Pensacola, FL"));
  });
  int flights = 0;
  QObject::connect(&rig.marks, &mov::app::MapMarks::flyRequested, &rig.marks,
                   [&] { ++flights; });
  rig.here.choose(1);
  CHECK(rig.selection.station() == twin());
  CHECK_FALSE(rig.here.isOpen());
  CHECK(chosen == 1);
  CHECK(flights == 0);
  // Closed, or no row: nothing.
  rig.here.choose(0);
  CHECK(rig.selection.station() == twin());
  rig.here.toggleSelected();
  REQUIRE(rig.here.isOpen());
  rig.here.choose(7);
  rig.here.choose(-1);
  CHECK(rig.selection.station() == twin());
  // The selected station itself: chosen, too.
  rig.here.choose(rig.here.rows()->selectedRow());
  CHECK(chosen == 2);
  CHECK_FALSE(rig.here.isOpen());
}

TEST_CASE("the selected station's label opens its stations and closes them",
          "[app][here]") {
  CrowdedRig rig;
  rig.here.toggleSelected();
  CHECK_FALSE(rig.here.isOpen());  // nothing is selected
  rig.selection.select(gauge());
  rig.here.toggleSelected();
  CHECK(rig.here.isOpen());
  CHECK(rig.here.at() == rig.marks.selected().at);
  rig.here.toggleSelected();
  CHECK_FALSE(rig.here.isOpen());
}

TEST_CASE("the stations close when the map or what it draws changes",
          "[app][here]") {
  CrowdedRig rig;
  rig.selection.select(gauge());
  rig.here.toggleSelected();
  REQUIRE(rig.here.isOpen());

  SECTION("the first step of a pan") {
    mov::test::MapView moved = mov::test::app::gulf_view;
    moved.centre = mov::test::location(30.4044, -87.2112 + pixel);
    rig.camera.setView(moved.box());
    CHECK_FALSE(rig.here.isOpen());
  }
  SECTION("not the same view again") {
    rig.camera.setView(mov::test::app::gulf_view.box());
    CHECK(rig.here.isOpen());
  }
  SECTION("another selection, and none") {
    rig.selection.clear();
    CHECK_FALSE(rig.here.isOpen());
  }
  SECTION("a type hidden that one of them has") {
    rig.layers.set_shown(rig.layers.shown() -
                         mov::core::TypeSet{ST::ndbc_buoy});
    CHECK_FALSE(rig.here.isOpen());
  }
  SECTION("a type hidden that none has") {
    rig.layers.set_shown(rig.layers.shown() -
                         mov::core::TypeSet{ST::usgs_stream});
    CHECK(rig.here.isOpen());
  }
  SECTION("a catalog without one of them") {
    rig.install_ndbc(
        R"({"id":"42040","name":"Far","lon":-88.237,"lat":29.207,"ndbc":{"platform_type":"buoy"}})");
    CHECK_FALSE(rig.here.isOpen());
  }
}

TEST_CASE("what a row says", "[app][here]") {
  CrowdedRig rig;
  const auto layer = mov::test::app::add_project(
      rig.projects, "io/imeds/msl_small.imeds", QStringLiteral("run.imeds"));
  static_cast<void>(layer);
  rig.compared.add(gauge());
  rig.selection.select(gauge());
  rig.here.toggleSelected();
  REQUIRE(rig.here.isOpen());
  CHECK(rig.shown(0, StationChoices::SourceRole).toString() ==
        QStringLiteral("noaa_coops"));
  CHECK(rig.shown(0, StationChoices::NetworkRole).toString() ==
        QStringLiteral("NOAA CO-OPS"));
  CHECK(rig.shown(0, StationChoices::DetailRole).toString() ==
        QStringLiteral("NOAA CO-OPS 8729840 · Water level, Meteorological"));
  CHECK(rig.shown(0, StationChoices::SelectedRole).toBool());
  CHECK(rig.shown(0, StationChoices::SpokenNameRole).toString() ==
        QStringLiteral("Pensacola, 8729840"));
  CHECK(rig.shown(0, StationChoices::SpokenDetailRole).toString() ==
        QStringLiteral(
            "NOAA CO-OPS, Water level, Meteorological, compared as A"));
  CHECK(rig.shown(1, StationChoices::SpokenDetailRole).toString() ==
        QStringLiteral("NDBC, Fixed stations"));
}

TEST_CASE("a project's station on a gauge", "[app][here]") {
  CrowdedRig rig;
  const mov::view::StationRef station =
      mov::view::ProjectStationRef{.layer = mov::test::app::add_project(
                                       rig.projects, "io/imeds/msl_small.imeds",
                                       QStringLiteral("run.imeds")),
                                   .station = 0};
  rig.selection.select(station);
  // Alone where the file puts it, in this view.
  CHECK(rig.marks.selected().more == 0);
  StationChoices rows{{.catalogs = rig.layers, .projects = rig.projects},
                      rig.selection,
                      rig.compared};
  rows.show({station, gauge()});
  CHECK(rows.selectedRow() == 0);
  CHECK(rows.data(rows.index(0), StationChoices::DetailRole).toString() ==
        QStringLiteral("run.imeds · project station"));
  CHECK(rows.data(rows.index(0), StationChoices::SpokenDetailRole).toString() ==
        QStringLiteral("run.imeds, project station"));
}

TEST_CASE("zooming in is offered where it parts the stations", "[app][here]") {
  CrowdedRig rig;
  rig.selection.select(gauge());
  std::vector<mov::app::GeoPoint> box;
  QObject::connect(&rig.here, &mov::app::StationsHere::zoomRequested, &rig.here,
                   [&](const mov::app::GeoPoint& south_west,
                       const mov::app::GeoPoint& north_east) {
                     box = {south_west, north_east};
                   });
  rig.here.zoomIn();  // not open
  CHECK(box.empty());
  // 5.5 px at style zoom 8 are 88 at 12.
  rig.here.toggleSelected();
  REQUIRE(rig.here.zoomParts());
  rig.here.zoomIn();
  CHECK_FALSE(rig.here.isOpen());
  REQUIRE(box.size() == 2);
  CHECK(box[0].lon < pensacola.lon());
  CHECK(box[1].lon > pensacola.lon());

  // A twin 37 m off stays on it.
  rig.install_ndbc(
      R"({"id":"PCLF1","name":"8729840 - Pensacola, FL","lon":-87.21082,"lat":30.4044,"ndbc":{"platform_type":"fixed"}})");
  rig.here.toggleSelected();
  REQUIRE(rig.here.isOpen());
  CHECK_FALSE(rig.here.zoomParts());
  box.clear();
  rig.here.zoomIn();
  CHECK(box.empty());
  CHECK(rig.here.isOpen());
}

TEST_CASE("the selected station's mark counts the others here",
          "[app][marks][here]") {
  CrowdedRig rig;
  rig.selection.select(gauge());
  CHECK(rig.marks.selected().more == 2);
  CHECK(rig.marks.mapDescription().endsWith(
      QStringLiteral("Selected: Pensacola, 2 more stations here")));
  // A type hidden, and shown again.
  const auto shown = rig.layers.shown();
  rig.layers.set_shown(shown - mov::core::TypeSet{ST::ndbc_buoy});
  CHECK(rig.marks.selected().more == 1);
  rig.layers.set_shown(shown);
  // Nearer, once the map settles: the twin alone is still on it.
  mov::test::MapView nearer = mov::test::app::gulf_view;
  nearer.zoom = 8.5;
  rig.camera.setView(nearer.box());
  CHECK(rig.marks.selected().more == 2);
  rig.time.advance(mov::app::MapCamera::settle_delay);
  CHECK(rig.marks.selected().more == 1);
}

TEST_CASE("the selected station is drawn on top of the others here",
          "[app][marks][here]") {
  CrowdedRig rig;
  rig.selection.select(buoy());
  // Its feature has its types, by which its layer's filter draws it.
  CHECK(rig.marks.selected().geojson.contains(
      QStringLiteral(R"("ndbc.buoy":true)")));
  // Alone, only its ring.
  rig.layers.set_shown(mov::core::TypeSet{ST::ndbc_buoy});
  REQUIRE(rig.marks.selected().more == 0);
  CHECK(rig.marks.selected().geojson.contains(
      QStringLiteral(R"("properties":{})")));
}

TEST_CASE("a station on the selected one gets no hover label",
          "[app][marks][here]") {
  CrowdedRig rig;
  const QPointF on_buoy =
      CrowdedRig::pixel_of(pensacola) + QPointF{-3.5 - 4.5, 0};
  rig.pointer.hoverAt(on_buoy);
  REQUIRE(mov::view::selected_station(rig.pointer.hovered()) == buoy());
  CHECK(rig.marks.hovered().shown);
  CHECK(rig.marks.hovered().more == 0);
  rig.selection.select(gauge());
  CHECK_FALSE(rig.marks.hovered().shown);
  // The hand stays: a click there does something.
  CHECK(rig.pointer.overStation());
  rig.selection.select(twin());  // on which the buoy does not lie
  CHECK(rig.marks.hovered().shown);
}

TEST_CASE("the stations at the selected one's place on the ground",
          "[app][here]") {
  CrowdedRig rig;
  // The gauge's record 2 km off, a buoy 50 m and another 200 m from it.
  rig.install_ndbc(
      R"({"id":"PCLF1","name":"8729840 - Pensacola, FL","lon":-87.2112,"lat":30.4224,"ndbc":{"platform_type":"fixed"}},)"
      R"({"id":"PNSB1","name":"Pensacola buoy","lon":-87.2112,"lat":30.40485,"ndbc":{"platform_type":"buoy"}},)"
      R"({"id":"PNSB2","name":"Another buoy","lon":-87.2112,"lat":30.4062,"ndbc":{"platform_type":"buoy"}})");
  mov::app::AlsoHere also{{.catalogs = rig.layers, .projects = rig.projects},
                          rig.selection,
                          rig.compared};
  int changes = 0;
  QObject::connect(&also, &mov::app::AlsoHere::changed, &also,
                   [&] { ++changes; });
  CHECK(also.rows()->count() == 0);
  CHECK(also.firstDetail().isEmpty());

  // A hidden type counts too.
  rig.layers.set_shown(mov::core::TypeSet{ST::coops_water_level});
  rig.selection.select(gauge());
  CHECK(changes == 1);
  CHECK(also.rows()->count() == 2);
  CHECK(also.rows()->station_at(0) == twin());
  CHECK(also.rows()->station_at(1) == buoy());
  CHECK(also.firstDetail() == QStringLiteral("NDBC PCLF1 · Fixed stations"));
  CHECK(also.firstSource() == QStringLiteral("ndbc"));

  also.toggleCompared(1);
  CHECK(rig.compared.slot_of(buoy()).has_value());
  also.choose(5);
  CHECK(rig.selection.station() == gauge());
  // And back: the record's gauge.
  also.choose(0);
  CHECK(rig.selection.station() == twin());
  REQUIRE(also.rows()->count() == 1);
  CHECK(also.rows()->station_at(0) == gauge());
  rig.selection.clear();
  CHECK(also.rows()->count() == 0);
}

TEST_CASE("the trial's choices tell their changes", "[app][here]") {
  OverlapTrial trial;
  CHECK(trial.version() == OverlapTrial::Version::List);
  CHECK(trial.opensOn() == OverlapTrial::OpensOn::SecondClick);
  int changes = 0;
  QObject::connect(&trial, &OverlapTrial::versionChanged, &trial,
                   [&] { ++changes; });
  QObject::connect(&trial, &OverlapTrial::opensOnChanged, &trial,
                   [&] { ++changes; });
  trial.setVersion(OverlapTrial::Version::List);
  trial.setOpensOn(OverlapTrial::OpensOn::SecondClick);
  CHECK(changes == 0);
  trial.setVersion(OverlapTrial::Version::FlyOut);
  trial.setOpensOn(OverlapTrial::OpensOn::FirstClick);
  CHECK(changes == 2);
}
