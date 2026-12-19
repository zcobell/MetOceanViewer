// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// MapMarks (docs/gui-design.md §5.5): the selected and hovered stations'
// ring sources and labels, following the selection, the pointer and the
// catalog installs, the fly-to of a selection made away from the map, and
// the map's accessible description.

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <vector>

#include "map_pointer_rig.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/map_marks.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/test/catalogs.hpp"

namespace {

using Catch::Matchers::WithinAbs;
using mov::app::StationMark;
using mov::test::app::buoy;
using mov::test::app::catalog_of;
using mov::test::app::catalog_text;
using mov::test::app::Coops;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::pensacola;
using mov::test::app::PointerRig;
using mov::test::app::ref;

/// The points of a mark's GeoJSON, as [lon, lat] pairs.
std::vector<QJsonArray> points_of(const StationMark& mark) {
  const QJsonDocument doc = QJsonDocument::fromJson(mark.geojson.toUtf8());
  REQUIRE(doc["type"] == QStringLiteral("FeatureCollection"));
  std::vector<QJsonArray> points;
  for (const auto& value : doc["features"].toArray()) {
    const QJsonObject geometry = value.toObject()["geometry"].toObject();
    REQUIRE(geometry["type"] == QStringLiteral("Point"));
    points.push_back(geometry["coordinates"].toArray());
  }
  return points;
}

}  // namespace

TEST_CASE("the selected station's mark: its name, place and ring source",
          "[app][marks]") {
  PointerRig rig;
  int changes = 0;
  QObject::connect(&rig.marks, &mov::app::MapMarks::selectedChanged, &rig.marks,
                   [&] { ++changes; });
  CHECK(not rig.marks.selected().shown);
  CHECK(points_of(rig.marks.selected()).empty());

  rig.selection.select(ref<Coops>("8729840"));
  const StationMark& mark = rig.marks.selected();
  CHECK(changes == 1);
  CHECK(mark.shown);
  CHECK(mark.name == QStringLiteral("Pensacola"));
  CHECK_THAT(mark.at.lat, WithinAbs(pensacola.lat(), 1e-12));
  CHECK_THAT(mark.at.lon, WithinAbs(pensacola.lon(), 1e-12));
  const std::vector<QJsonArray> points = points_of(mark);
  REQUIRE(points.size() == 1);
  CHECK(points[0][0].toDouble() == pensacola.lon());
  CHECK(points[0][1].toDouble() == pensacola.lat());

  rig.selection.clear();
  CHECK(changes == 2);
  CHECK(rig.marks.selected() == StationMark{});
}

TEST_CASE("a station with no name is labelled by its id", "[app][marks]") {
  PointerRig rig;
  rig.layers.install<Ndbc>(layer_of<Ndbc>(catalog_of<Ndbc>(catalog_text(
      "ndbc",
      R"({"id":"42040","name":"","lon":-88.237,"lat":29.207,"ndbc":{"platform_type":"buoy"}})"))));
  rig.selection.select(ref<Ndbc>("42040"));
  CHECK(rig.marks.selected().name == QStringLiteral("42040"));
}

TEST_CASE("a mark follows the catalogs", "[app][marks]") {
  PointerRig rig;
  int changes = 0;
  QObject::connect(&rig.marks, &mov::app::MapMarks::selectedChanged, &rig.marks,
                   [&] { ++changes; });
  // Not in the catalog in use: selected, with no ring or label.
  rig.selection.select(ref<Ndbc>("42040"));
  CHECK(rig.selection.active());
  CHECK(not rig.marks.selected().shown);
  CHECK(changes == 0);

  // A refresh brings it: the mark appears.
  rig.layers.install<Ndbc>(layer_of<Ndbc>(catalog_of<Ndbc>(catalog_text(
      "ndbc",
      R"({"id":"42040","name":"Mobile South","lon":-88.237,"lat":29.207,"ndbc":{"platform_type":"buoy"}})"))));
  CHECK(changes == 1);
  CHECK(rig.marks.selected().name == QStringLiteral("Mobile South"));
  // Another provider's install changes nothing.
  rig.layers.install<Coops>(rig.layers.layer<Coops>());
  CHECK(changes == 1);
}

TEST_CASE("the hovered station's mark, unless it is the selected one",
          "[app][marks]") {
  PointerRig rig;
  rig.show();
  int changes = 0;
  QObject::connect(&rig.marks, &mov::app::MapMarks::hoveredChanged, &rig.marks,
                   [&] { ++changes; });

  rig.pointer.hoverAt(PointerRig::pixel_of(buoy) + QPointF{3, 0});
  CHECK(changes == 1);
  CHECK(rig.marks.hovered().name == QStringLiteral("Pensacola buoy"));
  CHECK(not rig.marks.selected().shown);

  // Selected: one mark, the selection's.
  rig.pointer.tapAt(PointerRig::pixel_of(buoy) + QPointF{3, 0});
  CHECK(changes == 2);
  CHECK(not rig.marks.hovered().shown);
  CHECK(rig.marks.selected().name == QStringLiteral("Pensacola buoy"));

  rig.pointer.hoverAt(PointerRig::pixel_of(pensacola));
  CHECK(rig.marks.hovered().name == QStringLiteral("Pensacola"));
  rig.pointer.hoverExited();
  CHECK(not rig.marks.hovered().shown);
  CHECK(changes == 4);
}

TEST_CASE("a selection made away from the map flies to the station",
          "[app][marks]") {
  PointerRig rig;
  std::vector<mov::app::GeoPoint> flights;
  QObject::connect(
      &rig.marks, &mov::app::MapMarks::flyRequested, &rig.marks,
      [&](const mov::app::GeoPoint& to) { flights.push_back(to); });

  rig.selection.select(ref<Coops>("8729840"));  // in place
  CHECK(flights.empty());
  rig.selection.select(ref<Coops>("8729840"),
                       mov::app::Selection::Reveal::fly_to);
  REQUIRE(flights.size() == 1);
  CHECK(flights[0] == rig.marks.selected().at);
  // A station no catalog has: nowhere to fly.
  rig.selection.select(ref<Ndbc>("42040"), mov::app::Selection::Reveal::fly_to);
  CHECK(flights.size() == 1);
}

TEST_CASE("a fly-to waits for the install of its provider's layer",
          "[app][marks]") {
  PointerRig rig;
  std::vector<mov::app::GeoPoint> flights;
  QObject::connect(
      &rig.marks, &mov::app::MapMarks::flyRequested, &rig.marks,
      [&](const mov::app::GeoPoint& to) { flights.push_back(to); });
  const auto with_42040 = [] {
    return layer_of<Ndbc>(catalog_of<Ndbc>(catalog_text(
        "ndbc",
        R"({"id":"42040","name":"Mobile South","lon":-88.237,"lat":29.207,"ndbc":{"platform_type":"buoy"}})")));
  };
  // The startup: no NDBC layer yet (PNSB1's is kept for later).
  const mov::app::SharedLayer<Ndbc> without_42040 = rig.layers.layer<Ndbc>();
  rig.layers.install<Ndbc>(nullptr);

  SECTION("the layer that has it flies there") {
    rig.selection.select(ref<Ndbc>("42040"),
                         mov::app::Selection::Reveal::fly_to);
    CHECK(flights.empty());
    // Another provider's install does not end the wait.
    rig.layers.install<Coops>(rig.layers.layer<Coops>());
    CHECK(flights.empty());
    rig.layers.install<Ndbc>(with_42040());
    REQUIRE(flights.size() == 1);
    CHECK(flights[0] == rig.marks.selected().at);
    // Once: a later install of the same layer does not fly again.
    rig.layers.install<Ndbc>(with_42040());
    CHECK(flights.size() == 1);
  }
  SECTION("a layer without it ends the wait") {
    rig.selection.select(ref<Ndbc>("42040"),
                         mov::app::Selection::Reveal::fly_to);
    rig.layers.install<Ndbc>(without_42040);
    rig.layers.install<Ndbc>(with_42040());
    CHECK(flights.empty());
  }
  SECTION("a station an installed layer lacks does not wait") {
    // Long after the startup (a dimmed favorite, or a refresh that dropped
    // it): the next refresh must not move the map.
    rig.layers.install<Ndbc>(without_42040);
    rig.selection.select(ref<Ndbc>("42040"),
                         mov::app::Selection::Reveal::fly_to);
    rig.layers.install<Ndbc>(with_42040());
    CHECK(flights.empty());
  }
  SECTION("another selection ends the wait") {
    rig.selection.select(ref<Ndbc>("42040"),
                         mov::app::Selection::Reveal::fly_to);
    rig.selection.select(ref<Coops>("8729840"));
    rig.layers.install<Ndbc>(with_42040());
    CHECK(flights.empty());
  }
  SECTION("a selection in place does not wait") {
    rig.selection.select(ref<Ndbc>("42040"));
    rig.layers.install<Ndbc>(with_42040());
    CHECK(flights.empty());
  }
}

TEST_CASE("the map's description: the stations in view and the selection",
          "[app][marks]") {
  PointerRig rig;
  int changes = 0;
  QObject::connect(&rig.marks, &mov::app::MapMarks::mapDescriptionChanged,
                   &rig.marks, [&] { ++changes; });
  // No count yet, nothing selected.
  CHECK(rig.marks.mapDescription().isEmpty());
  rig.selection.select(ref<Coops>("8729840"));
  CHECK(rig.marks.mapDescription() == QStringLiteral("Selected: Pensacola"));
  CHECK(changes == 1);

  // A box around Pensacola alone: its gauge and the buoy beside it.
  rig.layers.set_count_box(mov::test::degrees(-87.3, -87.1, 30.5, 30.3));
  CHECK(rig.marks.mapDescription() ==
        QStringLiteral("2 stations in view. Selected: Pensacola"));
  CHECK(changes == 2);
  rig.selection.clear();
  CHECK(rig.marks.mapDescription() == QStringLiteral("2 stations in view"));
  // Only the buoy.
  rig.layers.set_count_box(mov::test::degrees(-87.205, -87.2, 30.5, 30.3));
  CHECK(rig.marks.mapDescription() == QStringLiteral("1 station in view"));
  CHECK(changes == 4);
}
