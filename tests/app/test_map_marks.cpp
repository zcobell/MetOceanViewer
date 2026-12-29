// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// MapMarks (docs/gui-design.md §5.5): the selected and hovered stations'
// ring sources and labels, following the selection, the pointer and the
// catalog installs, the compared stations' source, the fly-to of a selection
// made away from the map, and the map's accessible description.

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "map_pointer_rig.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/map_marks.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/time.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/must.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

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
namespace core = mov::core;
namespace view = mov::view;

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

/// A compared station as the map gets it.
struct Mark {
  std::string letter;
  bool highlighted = false;
  int level = 0;
  double lon = 0;
  double lat = 0;
  friend bool operator==(const Mark&, const Mark&) = default;
};
std::ostream& operator<<(std::ostream& out, const Mark& mark) {
  return out << mark.letter << (mark.highlighted ? "!" : "") << mark.level
             << " (" << mark.lon << ", " << mark.lat << ")";
}
Mark mark_at(std::string letter, mov::core::Location at,
             bool highlighted = false) {
  return {.letter = std::move(letter),
          .highlighted = highlighted,
          .level = 0,
          .lon = at.lon(),
          .lat = at.lat()};
}

/// The compared stations' marks, in the source's order.
std::vector<Mark> compared_in(const mov::app::MapMarks& marks) {
  const QJsonDocument doc = QJsonDocument::fromJson(marks.compared().toUtf8());
  REQUIRE(doc["type"] == QStringLiteral("FeatureCollection"));
  std::vector<Mark> out;
  for (const auto& value : doc["features"].toArray()) {
    const QJsonObject feature = value.toObject();
    const QJsonArray at = feature["geometry"]["coordinates"].toArray();
    const QJsonObject properties = feature["properties"].toObject();
    REQUIRE(properties["highlighted"].isBool());
    REQUIRE(properties["level"].isDouble());
    out.push_back({.letter = properties["letter"].toString().toStdString(),
                   .highlighted = properties["highlighted"].toBool(),
                   .level = properties["level"].toInt(),
                   .lon = at[0].toDouble(),
                   .lat = at[1].toDouble()});
  }
  return out;
}

/// The letter on a ring's one feature: "-" when it has none.
std::string letter_on(const StationMark& mark) {
  const QJsonDocument doc = QJsonDocument::fromJson(mark.geojson.toUtf8());
  const QJsonArray features = doc["features"].toArray();
  REQUIRE(features.size() == 1);
  const QJsonObject properties = features[0]["properties"].toObject();
  return properties.contains("letter")
             ? properties["letter"].toString().toStdString()
             : "-";
}

mov::view::StationRef pensacola_gauge() { return ref<Coops>("8729840"); }
mov::view::StationRef pensacola_buoy() { return ref<Ndbc>("PNSB1"); }

/// The member that `station` is.
mov::app::MemberId member_of(const mov::app::CompareSet& set,
                             const mov::view::StationRef& station) {
  const mov::view::CompareSlot slot = mov::test::must(set.slot_of(station));
  return mov::test::must(set.members()[slot.index()]).id;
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
  rig.layers.set_count_box(mov::test::degrees(-87.2, -87.195, 30.5, 30.3));
  CHECK(rig.marks.mapDescription() == QStringLiteral("1 station in view"));
  CHECK(changes == 4);
}

// ---- the compared stations (docs/chart-design.md §7.3) --------------------

TEST_CASE("each compared station is marked where it is, by its letter",
          "[app][marks][compare]") {
  PointerRig rig;
  int changes = 0;
  QObject::connect(&rig.marks, &mov::app::MapMarks::comparedChanged, &rig.marks,
                   [&] { ++changes; });
  CHECK(rig.marks.compared() == StationMark::no_features());

  rig.compared.add(pensacola_gauge());
  rig.compared.add(pensacola_buoy());
  CHECK(changes == 2);
  CHECK(compared_in(rig.marks) ==
        std::vector{mark_at("A", pensacola), mark_at("B", buoy)});

  // B keeps its letter when A leaves, and is marked while its row is hidden.
  rig.compared.remove(member_of(rig.compared, pensacola_gauge()));
  CHECK(compared_in(rig.marks) == std::vector{mark_at("B", buoy)});
  CHECK(changes == 3);
  rig.compared.set_shown(member_of(rig.compared, pensacola_buoy()), false);
  CHECK(compared_in(rig.marks) == std::vector{mark_at("B", buoy)});

  rig.compared.add(pensacola_gauge());
  CHECK(compared_in(rig.marks) ==
        std::vector{mark_at("A", pensacola), mark_at("B", buoy)});
  rig.compared.remove(member_of(rig.compared, pensacola_gauge()));
  rig.compared.remove(member_of(rig.compared, pensacola_buoy()));
  CHECK(rig.marks.compared() == StationMark::no_features());
}

TEST_CASE("a compared station with no place has no mark until it has one",
          "[app][marks][compare]") {
  PointerRig rig;
  rig.compared.add(ref<Ndbc>("42040"));  // not in the catalog in use
  rig.compared.add(pensacola_gauge());
  CHECK(compared_in(rig.marks) == std::vector{mark_at("B", pensacola)});

  rig.layers.install<Ndbc>(layer_of<Ndbc>(catalog_of<Ndbc>(catalog_text(
      "ndbc",
      R"({"id":"42040","name":"Mobile South","lon":-88.237,"lat":29.207,"ndbc":{"platform_type":"buoy"}})"))));
  CHECK(compared_in(rig.marks) ==
        std::vector{mark_at("A", mov::test::location(29.207, -88.237)),
                    mark_at("B", pensacola)});
}

TEST_CASE("stations that no catalog has are where the session had them",
          "[app][marks][compare][saved_answers]") {
  PointerRig rig;
  const auto away = ref<Coops>("9999999");
  const core::Location there =
      *core::Location::make({.lat = 29.5, .lon = -88.5});
  const core::TimeRange at =
      *core::TimeRange::make(core::Time{}, core::Time{std::chrono::hours{1}});
  view::SavedAnswer kept{
      {.range = *core::ResolvedRange::make(core::Between{.range = at}, at),
       .choice =
           view::CoopsAnswer{
               .station = std::get<view::CatalogRef<Coops>>(away).id,
               .wish = {.product = core::coops::ObservedVsPredicted{},
                        .datum = core::coops::Datum::msl,
                        .datum_by = view::DatumBy::by_default}},
       .fetched = core::Time{},
       .name = {},
       .location = there,
       .inputs = {}}};
  rig.selection.select(away);
  rig.compared.add(away);
  REQUIRE_FALSE(rig.marks.selected().shown);
  REQUIRE(compared_in(rig.marks).empty());
  rig.saved.replace(
      {std::make_shared<const view::SavedAnswer>(std::move(kept))});
  CHECK(rig.marks.selected().shown);
  CHECK(compared_in(rig.marks) == std::vector{mark_at("A", there)});
  rig.saved.replace({});
  CHECK(compared_in(rig.marks).empty());
}

TEST_CASE("a compared project station is marked until its layer goes",
          "[app][marks][compare]") {
  PointerRig rig;
  // As AppState wires them.
  QObject::connect(&rig.projects, &mov::app::ProjectLayerListModel::removed,
                   &rig.compared, &mov::app::CompareSet::forget_layer);
  const mov::view::LayerId layer = mov::test::app::add_project(
      rig.projects, "io/imeds/msl_small.imeds", QStringLiteral("run"));
  const mov::view::StationRef station =
      mov::view::ProjectStationRef{.layer = layer, .station = 0};
  rig.compared.add(station);
  const auto at =
      mov::test::must(mov::app::facts_of(rig.layers, rig.projects, station).at);
  CHECK(compared_in(rig.marks) == std::vector{mark_at("A", at)});
  rig.projects.remove(0);
  CHECK(rig.marks.compared() == StationMark::no_features());
}

TEST_CASE("a mark goes round the widest ring of its nest", "[app][marks]") {
  PointerRig rig;
  const auto add_run = [&](QString name) {
    return mov::test::app::add_table(rig.projects, mov::test::app::run_table(),
                                     std::move(name));
  };
  // The `widest_ring` of a source's one feature; -1 without.
  const auto widest = [](const QString& geojson) {
    const QJsonDocument doc = QJsonDocument::fromJson(geojson.toUtf8());
    const QJsonArray features = doc["features"].toArray();
    REQUIRE(features.size() == 1);
    return features[0]["properties"]["widest_ring"].toInt(-1);
  };
  const mov::view::StationRef station = mov::view::ProjectStationRef{
      .layer = add_run(QStringLiteral("first")), .station = 0};
  rig.selection.select(station);
  rig.compared.add(station);
  CHECK(widest(rig.marks.selected().geojson) == -1);
  CHECK(widest(rig.marks.compared()) == -1);
  add_run(QStringLiteral("second"));
  add_run(QStringLiteral("third"));
  CHECK(widest(rig.marks.selected().geojson) == 2);
  CHECK(widest(rig.marks.compared()) == 2);
  rig.projects.setShown(2, false);
  CHECK(widest(rig.marks.selected().geojson) == 1);
  CHECK(widest(rig.marks.compared()) == 1);
}

TEST_CASE("a compared station's mark follows its catalog",
          "[app][marks][compare]") {
  PointerRig rig;
  rig.compared.add(pensacola_buoy());
  rig.compared.add(pensacola_gauge());
  const auto refresh = [&rig](const char* stations) {
    rig.layers.install<Ndbc>(
        layer_of<Ndbc>(catalog_of<Ndbc>(catalog_text("ndbc", stations))));
  };
  // A refresh moves the buoy.
  refresh(
      R"({"id":"PNSB1","name":"Pensacola buoy","lon":-87.5,"lat":30.1,"ndbc":{"platform_type":"buoy"}})");
  CHECK(compared_in(rig.marks) ==
        std::vector{mark_at("A", mov::test::location(30.1, -87.5)),
                    mark_at("B", pensacola)});
  // One drops it: it stays in the set, with no mark.
  refresh(
      R"({"id":"42040","name":"Mobile South","lon":-88.237,"lat":29.207,"ndbc":{"platform_type":"buoy"}})");
  CHECK(compared_in(rig.marks) == std::vector{mark_at("B", pensacola)});
  CHECK(rig.compared.slot_of(pensacola_buoy()).has_value());
}

// The mark says that the station is in the set, not that its marker shows.
TEST_CASE("a compared station is marked while its network or layer is hidden",
          "[app][marks][compare]") {
  PointerRig rig;
  const mov::view::LayerId layer = mov::test::app::add_project(
      rig.projects, "io/imeds/msl_small.imeds", QStringLiteral("run"));
  rig.compared.add(pensacola_gauge());
  rig.compared.add(mov::view::ProjectStationRef{.layer = layer, .station = 0});
  const std::vector<Mark> both = compared_in(rig.marks);
  REQUIRE(both.size() == 2);
  rig.layers.set_shown(mov::core::TypeSet{});
  rig.projects.setShown(0, false);
  REQUIRE_FALSE(rig.projects.layers()[0].shown);
  CHECK(compared_in(rig.marks) == both);
}

TEST_CASE("compared stations at one place have a level each",
          "[app][marks][compare]") {
  PointerRig rig;
  rig.layers.install<Ndbc>(layer_of<Ndbc>(catalog_of<Ndbc>(catalog_text(
      "ndbc",
      R"({"id":"PCLF1","name":"Pensacola, FL","lon":-87.2112,"lat":30.4044,"ndbc":{"platform_type":"fixed"}})"))));
  rig.compared.add(pensacola_gauge());
  rig.compared.add(ref<Ndbc>("PCLF1"));
  Mark second = mark_at("B", pensacola);
  second.level = 1;
  CHECK(compared_in(rig.marks) == std::vector{mark_at("A", pensacola), second});
  // Alone there, B has the place's first level.
  rig.compared.remove(member_of(rig.compared, pensacola_gauge()));
  CHECK(compared_in(rig.marks) == std::vector{mark_at("B", pensacola)});
}

TEST_CASE("the highlighted member's mark says so", "[app][marks][compare]") {
  PointerRig rig;
  rig.compared.add(pensacola_gauge());
  rig.compared.add(pensacola_buoy());
  const mov::app::MemberId gauge = member_of(rig.compared, pensacola_gauge());
  int changes = 0;
  QObject::connect(&rig.marks, &mov::app::MapMarks::comparedChanged, &rig.marks,
                   [&] { ++changes; });

  rig.compared.highlight(gauge);
  CHECK(compared_in(rig.marks) ==
        std::vector{mark_at("A", pensacola, true), mark_at("B", buoy)});
  CHECK(changes == 1);
  rig.compared.highlight(gauge);
  CHECK(changes == 1);

  SECTION("another one takes it") {
    rig.compared.highlight(member_of(rig.compared, pensacola_buoy()));
    CHECK(compared_in(rig.marks) ==
          std::vector{mark_at("A", pensacola), mark_at("B", buoy, true)});
  }
  SECTION("none") {
    rig.compared.highlight(std::nullopt);
    CHECK(compared_in(rig.marks) ==
          std::vector{mark_at("A", pensacola), mark_at("B", buoy)});
  }
  SECTION("a member that left and came back is another one") {
    rig.compared.remove(gauge);
    CHECK(compared_in(rig.marks) == std::vector{mark_at("B", buoy)});
    rig.compared.add(pensacola_gauge());
    CHECK(compared_in(rig.marks) ==
          std::vector{mark_at("A", pensacola), mark_at("B", buoy)});
  }
}

TEST_CASE("a compared station's own ring says its letter",
          "[app][marks][compare]") {
  PointerRig rig;
  rig.show();
  int selected = 0;
  QObject::connect(&rig.marks, &mov::app::MapMarks::selectedChanged, &rig.marks,
                   [&] { ++selected; });
  rig.selection.select(pensacola_gauge());
  CHECK(letter_on(rig.marks.selected()) == "-");
  CHECK(selected == 1);

  // It joins, and leaves, while it is selected.
  rig.compared.add(pensacola_buoy());
  CHECK(selected == 1);
  rig.compared.add(pensacola_gauge());
  CHECK(selected == 2);
  CHECK(letter_on(rig.marks.selected()) == "B");
  rig.compared.remove(member_of(rig.compared, pensacola_gauge()));
  CHECK(letter_on(rig.marks.selected()) == "-");

  rig.pointer.hoverAt(PointerRig::pixel_of(buoy) + QPointF{3, 0});
  CHECK(letter_on(rig.marks.hovered()) == "A");
}
