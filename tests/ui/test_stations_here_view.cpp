// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The stations and high-water marks that lie on each other, as the user picks
// one: the selected station's label with
// its "+2" (MapStationLabel.qml) and the list (StationChoiceList.qml), wired by
// StationsHereView.qml and MapPointerArea.qml as in StationMap.qml, over the
// composition's view-models.
// The map is Qt Location's empty one (itemsoverlay), which draws no station:
// what the markers do is in test_map_layers.cpp, the rules of the taps in
// tests/app/test_stations_here.cpp.

#include <QByteArray>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "../app/hwm_fixtures.hpp"
#include "control_checklist.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/map_pointer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/stations_here.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/map_view.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/application.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

using mov::core::provider::Coops;
using mov::core::provider::Ndbc;

template <mov::io::CatalogProvider P>
mov::app::SharedLayer<P> layer_of(std::string_view text) {
  auto read = mov::io::parse_station_catalog(
      text,
      mov::core::Time{std::chrono::sys_days{std::chrono::year{2030} / 1 / 1}},
      {});
  REQUIRE(read.has_value());
  auto* const catalog = std::get_if<mov::io::Catalog<P>>(&read->value);
  REQUIRE(catalog != nullptr);
  auto built = mov::app::build_layer<P>(
      std::make_shared<const mov::io::Catalog<P>>(std::move(*catalog)));
  REQUIRE(built.has_value());
  return *std::move(built);
}

mov::view::StationRef gauge() {
  return mov::view::CatalogRef<Coops>{.id =
                                          providers::station<Coops>("8729840")};
}
mov::view::StationRef buoy(int i) {
  return mov::view::CatalogRef<Ndbc>{
      .id = providers::station<Ndbc>("B" + std::to_string(100 + i))};
}

const mov::core::Location pensacola = location(30.4044, -87.2112);

/// StationMap.qml's items for the stations here, on a map without tiles whose
/// Pensacola is at `at`. The window is Details' and the drawer's as MapLayout
/// has them; a card stands where Details would.
const QByteArray map_with_label = R"(
import QtQuick
import QtLocation
import QtPositioning
import MetOceanViewer
import MetOceanViewer.Design
Item {
    id: root
    required property AppState appState
    property bool detailsOpen: false
    property real detailsX: 600
    property int zooms: 0
    property MapLayout mapLayout: MapLayout {
        windowWidth: root.width
        windowHeight: root.height
        topRowBottom: 66
        closedDrawerRight: 80
        drawerRight: 80
        bottomInset: 32
        detailsOpen: root.detailsOpen
        detailsX: root.detailsX
        detailsY: 74
        detailsImplicitHeight: 400
    }
    Item {
        id: mapItem
        objectName: "mapItem"
        anchors.fill: parent
        focusPolicy: Qt.TabFocus
        Map {
            id: map
            anchors.fill: parent
            plugin: Plugin { name: "itemsoverlay" }
            center: QtPositioning.coordinate(30.4044, -87.2112)
            zoomLevel: 9
        }
        MapPointerArea {
            parent: map
            anchors.fill: parent
            mapPointer: root.appState.mapPointer
            stationsHere: root.appState.stationsHere
        }
        MapStationLabel {
            id: label
            objectName: "selectionLabel"
            parent: map
            z: 2
            mark: root.appState.mapMarks.selected
            stationMap: map
            mapLayout: root.mapLayout
            othersShown: root.appState.stationsHere.open
            onOthersRequested: root.appState.stationsHere.toggleSelected()
        }
        StationsHereView {
            anchors.fill: parent
            here: root.appState.stationsHere
            map: map
            mapLayout: root.mapLayout
            label: label
            mapItem: mapItem
        }
        Connections {
            target: root.appState.stationsHere
            function onZoomRequested() { root.zooms += 1; }
        }
    }
    TextField {
        objectName: "elsewhere"
        x: 600
        y: 10
        width: 150
        Accessible.name: "Search"
    }
}
)";

/// `others` buoys within 4 px of Pensacola's gauge, B100 "Buoy 0" and on: the
/// first 3 px east of it, the rest on it.
struct HereRig {
  explicit HereRig(const std::filesystem::path& dir, int others = 2,
                   QPointF size = {1000, 700})
      : view{.centre = pensacola,
             .zoom = 8,
             .width = size.x(),
             .height = size.y()},
        root{mov::app::AppServicesOptions::in_directory(dir),
             mov::ui::NoMapboxCheck{}} {
    mov::app::AppState& state = root.state();
    state.stationLayers()->install<Coops>(
        layer_of<Coops>(catalog_text("noaa_coops", four_coops_stations)));
    std::string buoys;
    for (int i = 0; i < others; ++i) {
      const double lon = pensacola.lon() + (i == 0 ? 3 * 360.0 / 131072.0 : 0);
      buoys += std::string{i == 0 ? "" : ","} + R"({"id":"B)" +
               std::to_string(100 + i) + R"(","name":"Buoy )" +
               std::to_string(i) + R"(","lon":)" + std::to_string(lon) +
               R"(,"lat":30.4044,"ndbc":{"platform_type":"buoy"}})";
    }
    state.stationLayers()->install<Ndbc>(
        layer_of<Ndbc>(catalog_text("ndbc", buoys)));
    state.mapCamera()->setView(view.box());
    static_cast<void>(require_loaded(harness.load_source(
        map_with_label, {{QStringLiteral("appState"),
                          QVariant::fromValue(static_cast<QObject*>(&state))},
                         {QStringLiteral("width"), view.width},
                         {QStringLiteral("height"), view.height}})));
    REQUIRE(harness.show());
  }

  [[nodiscard]] mov::app::AppState& state() { return root.state(); }
  [[nodiscard]] mov::app::StationsHere& here() {
    return *state().stationsHere();
  }
  [[nodiscard]] auto selected() { return state().selection()->station(); }
  [[nodiscard]] QPointF middle() const { return view.pixel_of(pensacola); }
  [[nodiscard]] QQuickItem* pill() const {
    return item_named(harness, "stationsHereButton");
  }
  [[nodiscard]] QObject* list() const {
    return popup_named(harness, "stationsHereList");
  }
  /// The item `name` in `popup`.
  [[nodiscard]] static QQuickItem* in(const QObject& popup,
                                      const QString& name) {
    return item_in(*part(popup, "contentItem"), name.toLatin1().constData());
  }
  [[nodiscard]] QQuickItem* row(int i) const {
    return in(*list(), QStringLiteral("stationChoice%1").arg(i));
  }
  /// Waits until the map has put the selected station's label beside its
  /// marker, a frame after it is shown.
  void wait_for_label() const {
    REQUIRE(drive_until(
        [this] { return std::abs(scene_y(*pill()) - middle().y()) < 1; }, 5s));
  }
  [[nodiscard]] static double scene_y(const QQuickItem& item) {
    return item.mapToScene(QPointF{0, item.height() / 2}).y();
  }
  /// Selects the gauge and opens its stations with a second click on it.
  QObject& open() {
    state().selection()->select(gauge());
    harness.click(middle());
    REQUIRE(here().isOpen());
    REQUIRE(wait_until_opened(*list()));
    wait_for_label();
    return *list();
  }

  MapView view;
  mov::ui::CompositionRoot root;
  QuickHarness harness;
};

QRectF scene_rect(const QQuickItem& item) {
  return item.mapRectToScene(QRectF{0, 0, item.width(), item.height()});
}

}  // namespace

TEST_CASE("the selected station's label counts the others and opens them",
          "[ui][here]") {
  const ScratchDir dir;
  HereRig rig{dir.path()};
  rig.state().selection()->select(gauge());
  const QQuickItem& pill = *rig.pill();
  CHECK(pill.isEnabled());
  CHECK(item_in(pill, "stationsHereCount")->property("text") ==
        QStringLiteral("+2"));
  CHECK(rig.harness.accessibility_tree().contains(
      QStringLiteral("Button \"2 more stations here\"")));
  check_target_size(pill);
  // Right of the marker, level with it.
  rig.wait_for_label();
  CHECK(std::abs(scene_rect(pill).left() - rig.middle().x() - 24) < 1);
  CHECK(std::abs(scene_rect(pill).center().y() - rig.middle().y()) < 1);

  // A click on it opens the list, the next one closes it.
  rig.harness.click(pill);
  CHECK(rig.here().isOpen());
  REQUIRE(wait_until_opened(*rig.list()));
  CHECK(rig.selected() == gauge());
  rig.harness.click(pill);
  CHECK_FALSE(rig.here().isOpen());
  REQUIRE(wait_until_closed(*rig.list()));

  // Closed, the list left the focus to the map. From the keyboard: Tab, Enter,
  // and Escape gives the label the focus back.
  CHECK(item_named(rig.harness, "mapItem")->hasActiveFocus());
  tab(rig.harness);
  REQUIRE(pill.hasActiveFocus());
  CHECK(focus_ring_shown(pill));
  rig.harness.press_key(Qt::Key_Return);
  REQUIRE(wait_until_opened(*rig.list()));
  rig.harness.press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(*rig.list()));
  CHECK_FALSE(rig.here().isOpen());
  CHECK(pill.hasActiveFocus());
  CHECK(focus_ring_shown(pill));
}

TEST_CASE("a station alone has a plain label, which the map lies under",
          "[ui][here]") {
  const ScratchDir dir;
  HereRig rig{dir.path(), 1};
  // The buoy's type hidden: the gauge is alone.
  auto& layers = *rig.state().stationLayers();
  layers.set_shown(layers.shown() -
                   mov::core::TypeSet{mov::core::StationType::ndbc_buoy});
  rig.state().selection()->select(gauge());
  const QQuickItem& pill = *rig.pill();
  CHECK_FALSE(pill.isEnabled());
  CHECK_FALSE(rig.harness.accessibility_tree().contains(
      QStringLiteral("more station")));
  rig.wait_for_label();
  // Its click is one on the empty map (decision 145).
  rig.harness.click(pill);
  CHECK_FALSE(rig.state().selection()->active());

  layers.set_shown(layers.shown() |
                   mov::core::TypeSet{mov::core::StationType::ndbc_buoy});
  rig.state().selection()->select(gauge());
  CHECK(rig.harness.accessibility_tree().contains(
      QStringLiteral("Button \"1 more station here\"")));
}

TEST_CASE("over 99 others the label says +99", "[ui][here]") {
  const ScratchDir dir;
  HereRig rig{dir.path(), 120};
  rig.state().selection()->select(gauge());
  CHECK(item_in(*rig.pill(), "stationsHereCount")->property("text") ==
        QStringLiteral("+99"));
  CHECK(rig.harness.accessibility_tree().contains(
      QStringLiteral("Button \"120 more stations here\"")));
}

TEST_CASE("the label goes left of the marker where Details would cut it",
          "[ui][here]") {
  const ScratchDir dir;
  HereRig rig{dir.path()};
  rig.state().selection()->select(gauge());
  const QQuickItem& pill = *rig.pill();
  const auto is_left = [&] {
    return scene_rect(pill).right() < rig.middle().x();
  };
  rig.wait_for_label();
  CHECK_FALSE(is_left());
  QObject& root = rig.harness.root();
  // Details 60 px right of the marker.
  root.setProperty("detailsX", rig.middle().x() + 60);
  CHECK_FALSE(is_left());
  root.setProperty("detailsOpen", true);
  CHECK(drive_until(is_left, 5s));
  CHECK(std::abs(scene_rect(pill).right() - rig.middle().x() + 24) < 1);
  // Room enough beside it.
  root.setProperty("detailsX", rig.middle().x() + 300);
  CHECK(drive_until([&] { return not is_left(); }, 5s));
}

TEST_CASE("the list holds the stations, the selected one checked",
          "[ui][here]") {
  const bool dark = GENERATE(false, true);
  const ScratchDir dir;
  HereRig rig{dir.path()};
  set_token_input(rig.harness, "dark", dark);
  rig.state().compare().set().add(buoy(1));
  const QObject& list = rig.open();
  check_drawn_in_window(rig.harness, list);
  const QString tree = rig.harness.accessibility_tree();
  INFO(tree.toStdString());
  CHECK(tree.contains(QStringLiteral("Heading \"3 stations here\"")));
  CHECK(tree.contains(QStringLiteral("List \"3 stations here\"")));
  CHECK(tree.contains(QStringLiteral("ListItem \"Pensacola, 8729840\"")));
  CHECK(tree.contains(QStringLiteral("ListItem \"Buoy 0, B100\"")));
  CHECK(tree.contains(QStringLiteral("selected")));
  CHECK(
      tree.contains(QStringLiteral("Button \"Zoom in to these 3 stations\"")));
  CHECK(list.property("highlight") == 0);
  // The disc in its source's color.
  const QQuickItem& gauge_row = *rig.row(0);
  CHECK(gauge_row.height() == 46);
  CHECK(gauge_row.width() > 300);
  // Under the label, its left edge at the label's.
  const QRectF face = scene_rect(*part(list, "background"));
  CHECK(std::abs(face.left() - scene_rect(*rig.pill()).left()) < 1);
  CHECK(face.top() > scene_rect(*rig.pill()).bottom());
}

TEST_CASE("the list's keys move, compare and select", "[ui][here]") {
  const ScratchDir dir;
  HereRig rig{dir.path()};
  QObject& list = rig.open();
  const auto highlight = [&] { return list.property("highlight").toInt(); };
  rig.harness.press_key(Qt::Key_Up);
  CHECK(highlight() == 0);
  rig.harness.press_key(Qt::Key_Down);
  CHECK(highlight() == 1);
  rig.harness.press_key(Qt::Key_End);  // the row that zooms
  CHECK(highlight() == 3);
  rig.harness.press_key(Qt::Key_Down);
  CHECK(highlight() == 3);
  rig.harness.press_key(Qt::Key_Home);
  rig.harness.press_key(Qt::Key_Down);
  rig.harness.press_key(Qt::Key_Return, Qt::ShiftModifier);
  CHECK(rig.state().compare().set().slot_of(buoy(0)).has_value());
  CHECK(is_open(list));
  CHECK(rig.selected() == gauge());
  const Qt::Key key = GENERATE(Qt::Key_Return, Qt::Key_Space);
  CAPTURE(key);
  rig.harness.press_key(key);
  CHECK(rig.selected() == buoy(0));
  CHECK(wait_until_closed(list));
  // The mouse opened it: the map has the focus, without a ring.
  CHECK(item_named(rig.harness, "mapItem")->hasActiveFocus());
}

TEST_CASE("the list's rows take the mouse", "[ui][here]") {
  const ScratchDir dir;
  HereRig rig{dir.path()};
  const QObject& list = rig.open();
  SECTION("a click selects") {
    rig.harness.click(*rig.row(2));
    CHECK(rig.selected() == buoy(1));
    CHECK(wait_until_closed(list));
  }
  SECTION("a Shift click compares, and again takes out") {
    const QPointF at = scene_rect(*rig.row(1)).center();
    rig.harness.click(at, Qt::LeftButton, Qt::ShiftModifier);
    CHECK(rig.state().compare().set().slot_of(buoy(0)).has_value());
    CHECK(is_open(list));
    rig.harness.click(at, Qt::LeftButton, Qt::ShiftModifier);
    CHECK_FALSE(rig.state().compare().set().slot_of(buoy(0)).has_value());
    // Without Shift it selects.
    rig.harness.click(at);
    CHECK(rig.selected() == buoy(0));
  }
  SECTION("the pointer over a row hovers no marker under it") {
    rig.harness.hover(rig.middle());
    REQUIRE(rig.state().mapPointer()->hovered());
    // Where the pointer comes in moves no highlight: the list may have opened
    // under it.
    rig.harness.hover(*rig.row(2));
    CHECK(list.property("highlight") == 0);
    rig.harness.hover(*rig.row(1));
    CHECK(list.property("highlight") == 1);
    CHECK_FALSE(rig.state().mapPointer()->hovered());
  }
  SECTION("Escape closes it and gives the map the focus") {
    rig.harness.press_key(Qt::Key_Escape);
    CHECK(wait_until_closed(list));
    CHECK_FALSE(rig.here().isOpen());
    CHECK(rig.selected() == gauge());
    CHECK(item_named(rig.harness, "mapItem")->hasActiveFocus());
  }
  SECTION("the last row zooms the map in") {
    rig.harness.click(*HereRig::in(list, QStringLiteral("zoomToStations")));
    CHECK(rig.harness.root().property("zooms") == 1);
    CHECK(wait_until_closed(list));
    CHECK(rig.selected() == gauge());
  }
  SECTION("a click on the marker closes it for good") {
    rig.harness.click(rig.middle());
    CHECK(wait_until_closed(list));
    CHECK_FALSE(rig.here().isOpen());
    CHECK(rig.selected() == gauge());
    rig.harness.click(rig.middle());
    CHECK(rig.here().isOpen());
  }
  SECTION("a click on empty map closes it and keeps the selection") {
    rig.harness.click(QPointF{120, 600});
    CHECK(wait_until_closed(list));
    CHECK(rig.selected() == gauge());
  }
  SECTION("a click elsewhere closes it and has the focus") {
    const QQuickItem& elsewhere = *item_named(rig.harness, "elsewhere");
    rig.harness.click(elsewhere);
    CHECK(wait_until_closed(list));
    CHECK(elsewhere.hasActiveFocus());
  }
}

TEST_CASE("the map's move closes the stations", "[ui][here]") {
  const ScratchDir dir;
  HereRig rig{dir.path()};
  const QObject& list = rig.open();
  MapView moved = rig.view;
  moved.zoom = 8.2;
  rig.state().mapCamera()->setView(moved.box());
  CHECK_FALSE(rig.here().isOpen());
  CHECK(wait_until_closed(list));
}

TEST_CASE("a long list scrolls in the room there is", "[ui][here]") {
  const ScratchDir dir;
  const QPointF size = GENERATE(QPointF{1000, 700}, QPointF{960, 600});
  HereRig rig{dir.path(), 35, size};
  const QObject& list = rig.open();
  check_drawn_in_window(rig.harness, list);
  const QRectF face = scene_rect(*part(list, "background"));
  CHECK(face.top() >= 66);
  CHECK(face.bottom() <= size.y() - 66);
  const QQuickItem& rows = *HereRig::in(list, QStringLiteral("stationChoices"));
  CHECK(rows.property("count") == 36);
  CHECK(rows.height() <= 8 * 46);
  CHECK(rows.height() >= 2 * 46);
  // The keys bring the last station into view.
  rig.harness.press_key(Qt::Key_End);
  rig.harness.press_key(Qt::Key_Up);
  rig.harness.press_key(Qt::Key_Return);
  CHECK(rig.selected() != gauge());
  CHECK(wait_until_closed(list));
}

TEST_CASE("a long list beside Details ends above the map's buttons",
          "[ui][here]") {
  const ScratchDir dir;
  HereRig rig{dir.path(), 35, {960, 600}};
  QObject& root = rig.harness.root();
  root.setProperty("detailsX", 424);
  root.setProperty("detailsOpen", true);
  const QObject& list = rig.open();
  const QRectF face = scene_rect(*part(list, "background"));
  // Over the buttons' columns, 16 to 169 px from the left.
  CHECK(face.left() < 169);
  // The row of buttons begins at 542.
  CHECK(face.bottom() <= 542 - 8);
}

TEST_CASE("the list stays clear of the open Details", "[ui][here]") {
  const ScratchDir dir;
  HereRig rig{dir.path()};
  QObject& root = rig.harness.root();
  root.setProperty("detailsX", 620);
  root.setProperty("detailsOpen", true);
  const QObject& list = rig.open();
  const QRectF face = scene_rect(*part(list, "background"));
  CHECK(face.right() <= 620 - 8 + 0.5);
  CHECK(face.left() >= 80);
}

TEST_CASE("without a selected station here the list is under the marker",
          "[ui][here]") {
  const ScratchDir dir;
  HereRig rig{dir.path()};
  // The first Shift click compares the topmost, the second lists them.
  rig.harness.click(rig.middle(), Qt::LeftButton, Qt::ShiftModifier);
  REQUIRE(rig.state().compare().set().slot_of(gauge()).has_value());
  rig.harness.click(rig.middle(), Qt::LeftButton, Qt::ShiftModifier);
  REQUIRE(wait_until_opened(*rig.list()));
  CHECK_FALSE(rig.state().selection()->active());
  const QRectF face = scene_rect(*part(*rig.list(), "background"));
  CHECK(face.top() > rig.middle().y());
  CHECK(face.top() < rig.middle().y() + 30);
  rig.harness.press_key(Qt::Key_Down);
  rig.harness.press_key(Qt::Key_Return);
  CHECK(rig.selected() == buoy(0));
}

TEST_CASE("the list shows a mark as the map does, and offers no comparing",
          "[ui][here][marks]") {
  const ScratchDir dir;
  HereRig rig{dir.path(), 1};
  auto& layers = *rig.state().stationLayers();
  layers.set_shown(layers.shown() -
                   mov::core::TypeSet{mov::core::StationType::ndbc_buoy});
  const mov::core::LatLon place{.lat = pensacola.lat(), .lon = pensacola.lon()};
  const mov::view::LayerId layer = mov::test::app::add_marks(
      *rig.state().projectLayers(), QStringLiteral("Ivan"),
      {mov::test::app::mark_at(place, 3.32),
       mov::test::app::mark_at(place, 2.07)});
  static_cast<void>(rig.open());
  const QString tree = rig.harness.accessibility_tree();
  INFO(tree.toStdString());
  CHECK(tree.contains(QStringLiteral("List \"1 station and 2 marks here\"")));
  CHECK(tree.contains(QStringLiteral("ListItem \"Mark 1 · +0.55 m\"")));
  CHECK(tree.contains(QStringLiteral("ListItem \"Mark 2 · −0.70 m\"")));
  CHECK(item_in(*rig.row(0), "markSwatch")->isVisible());
  CHECK_FALSE(item_in(*rig.row(2), "markSwatch")->isVisible());
  // With Shift nothing happens on a mark, and the list stays.
  rig.harness.click(scene_rect(*rig.row(1)).center(), Qt::LeftButton,
                    Qt::ShiftModifier);
  CHECK(rig.here().isOpen());
  CHECK(std::ranges::none_of(
      rig.state().compare().set().members(),
      [](const auto& member) { return member.has_value(); }));
  rig.harness.click(*rig.row(1));
  CHECK(rig.state().selection()->mark() ==
        mov::view::HwmRef{.layer = layer, .mark = 1});
}
