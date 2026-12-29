// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// MapPointerArea.qml over the composition's MapPointer (docs/gui-design.md
// §4.1, §5.3, §5.5): clicks and hovers sent to its window reach the
// selection and the hover, where markers overlap too, and the pointing
// hand shows over a station; a card over a marker keeps them from it. A click
// on empty map clears the selection (decision 145), but not a drag, a Shift
// click or a click that closes a popover or a menu. No map:
// the camera is told the view the map would report (mov/test/map_view.hpp), and
// the area stands where the map would, so its pixels are the view's.

#include <QByteArray>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>

#include "control_checklist.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/map_marks.hpp"
#include "mov/app/map_pointer.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/geo.hpp"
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
#include "mov/view/mark_ref.hpp"
#include "mov/view/station_ref.hpp"

namespace {

using mov::test::is_open;
using mov::test::open_popup;
using mov::test::part;
using mov::test::popup_named;
using mov::test::wait_until_closed;

using mov::core::provider::Coops;
using mov::core::provider::Ndbc;

/// P's layer of the catalog `text`.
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

template <mov::io::CatalogProvider P>
mov::view::StationRef ref(std::string_view id) {
  return mov::view::CatalogRef<P>{.id = mov::test::providers::station<P>(id)};
}

// Pensacola's CO-OPS gauge and an NDBC buoy 4.5 px east of it at style zoom
// 8, where a gauge's disc is 5 px in radius: the discs overlap, and the
// gauge's layer is drawn on top.
const mov::core::Location pensacola = mov::test::location(30.4044, -87.2112);
const mov::core::Location buoy = mov::test::location(30.4044, -87.19884);
const mov::test::MapView view{
    .centre = pensacola, .zoom = 8, .width = 800, .height = 600};

/// MapPointerArea where Main.qml puts it, under the shell: with
/// `withPanel`, a Card (what the shell's panels are) over Pensacola and the
/// buoy, as a side panel or Details may lie over markers. In the north-east
/// corner, far from the stations, a popover, a menu, a picker's list and a
/// tooltip, each to be opened.
const QByteArray area_under_panel = R"(
import QtQuick
import MetOceanViewer
import MetOceanViewer.Design
Item {
    id: root
    required property MapPointer mapPointer
    property bool withPanel: false
    MapPointerArea {
        objectName: "area"
        anchors.fill: parent
        mapPointer: root.mapPointer
    }
    Card {
        objectName: "panel"
        visible: root.withPanel
        x: 300
        y: 200
        width: 200
        height: 200
    }
    Item {
        x: 640
        y: 20
        width: 120
        height: 24
        Popover {
            objectName: "popover"
            y: parent.height
            contentItem: TextLabel { text: "Range" }
        }
        Menu {
            objectName: "menu"
            y: parent.height
            MenuRow { text: "Settings" }
        }
        ToolTip {
            objectName: "toolTip"
            text: "Help"
        }
    }
    PickerField {
        objectName: "picker"
        x: 640
        y: 60
        width: 120
        Accessible.name: "Datum"
        model: ["MLLW", "MSL"]
    }
}
)";

/// The area in an 800 × 600 window over the composition's AppState, with
/// the Gulf's CO-OPS stations and the buoy installed and the camera on
/// `view`.
struct AreaRig {
  explicit AreaRig(const std::filesystem::path& dir, bool with_panel = false)
      : root{mov::app::AppServicesOptions::in_directory(dir),
             mov::ui::NoMapboxCheck{}} {
    mov::app::AppState& state = root.state();
    state.stationLayers()->install<Coops>(layer_of<Coops>(
        mov::test::catalog_text("noaa_coops", mov::test::four_coops_stations)));
    state.stationLayers()->install<Ndbc>(layer_of<Ndbc>(mov::test::catalog_text(
        "ndbc",
        R"({"id":"PNSB1","name":"Pensacola buoy","lon":-87.19884,"lat":30.4044,"ndbc":{"platform_type":"buoy"}})")));
    state.mapCamera()->setView(view.box());
    static_cast<void>(mov::test::require_loaded(harness.load_source(
        area_under_panel,
        {{QStringLiteral("mapPointer"),
          QVariant::fromValue(static_cast<QObject*>(state.mapPointer()))},
         {QStringLiteral("withPanel"), with_panel},
         {QStringLiteral("width"), view.width},
         {QStringLiteral("height"), view.height}})));
    REQUIRE(harness.show());
  }

  [[nodiscard]] mov::app::AppState& state() { return root.state(); }
  [[nodiscard]] auto selected() { return state().selection()->station(); }
  [[nodiscard]] auto hovered() {
    return mov::view::selected_station(state().mapPointer()->hovered());
  }
  [[nodiscard]] int cursor() const {
    const QObject* const hover =
        harness.find_object(QStringLiteral("mapHover"));
    REQUIRE(hover != nullptr);
    return hover->property("cursorShape").toInt();
  }

  mov::ui::CompositionRoot root;
  mov::test::QuickHarness harness;
};

/// `dx` px east of `at` in the view.
QPointF beside(mov::core::Location at, double dx) {
  return view.pixel_of(at) + QPointF{dx, 0};
}

}  // namespace

TEST_CASE("a click on a marker selects its station; on empty map, nothing",
          "[map-pointer]") {
  const mov::test::ScratchDir dir;
  AreaRig rig{dir.path()};
  CHECK(not rig.state().selection()->active());

  rig.harness.click(beside(buoy, 3));  // the buoy alone
  CHECK(rig.selected() == ref<Ndbc>("PNSB1"));
  rig.harness.click(beside(buoy, 0));  // both discs: the gauge on top
  CHECK(rig.selected() == ref<Coops>("8729840"));
  CHECK(rig.state().mapMarks()->selected().name == QStringLiteral("Pensacola"));

  // Another button selects nothing.
  rig.harness.click(beside(buoy, 3), Qt::RightButton);
  CHECK(rig.selected() == ref<Coops>("8729840"));
  // Nor does it clear.
  rig.harness.click(beside(pensacola, -40), Qt::RightButton);
  CHECK(rig.selected() == ref<Coops>("8729840"));

  // Decision 145: a click off the stations clears the selection.
  rig.harness.click(beside(pensacola, -40));  // empty map
  CHECK(not rig.state().selection()->active());
}

TEST_CASE("a drag on empty map keeps the selection", "[map-pointer]") {
  const mov::test::ScratchDir dir;
  AreaRig rig{dir.path()};
  rig.harness.click(beside(buoy, 3));
  REQUIRE(rig.selected() == ref<Ndbc>("PNSB1"));

  // A pan of the map, there is none here, and one back.
  rig.harness.pointer().drag(beside(pensacola, -40), {-80, 30});
  CHECK(rig.selected() == ref<Ndbc>("PNSB1"));
  rig.harness.pointer().drag(beside(pensacola, -120), {80, -30});
  CHECK(rig.selected() == ref<Ndbc>("PNSB1"));
}

TEST_CASE("a click on empty map leaves Compare open", "[map-pointer]") {
  const mov::test::ScratchDir dir;
  AreaRig rig{dir.path()};
  rig.harness.click(beside(buoy, 3), Qt::LeftButton, Qt::ShiftModifier);
  rig.state().comparePanel()->setComparing(true);
  rig.harness.click(beside(buoy, 0));
  REQUIRE(rig.selected() == ref<Coops>("8729840"));

  rig.harness.click(beside(pensacola, -40));
  CHECK(not rig.state().selection()->active());
  CHECK(rig.state().comparePanel()->comparing());
  CHECK(rig.state().compare().set().slot_of(ref<Ndbc>("PNSB1")).has_value());
}

// A press outside a popover or a menu closes it, and that is all it does:
// the user did not mean the map. A tooltip is not such a popup.
TEST_CASE("a click on empty map with a popover or a menu open only closes it",
          "[map-pointer]") {
  const mov::test::ScratchDir dir;
  AreaRig rig{dir.path()};
  QObject* const picker = popup_named(rig.harness, "picker");
  for (QObject* const popup :
       {popup_named(rig.harness, "popover"), popup_named(rig.harness, "menu"),
        picker->property("popup").value<QObject*>()}) {
    REQUIRE(popup != nullptr);
    INFO("popup " << popup->objectName().toStdString() << " "
                  << popup->metaObject()->className());
    rig.harness.click(beside(buoy, 3));
    REQUIRE(rig.selected() == ref<Ndbc>("PNSB1"));
    open_popup(*popup);

    rig.harness.click(beside(pensacola, -40));
    CHECK(wait_until_closed(*popup));
    CHECK(rig.selected() == ref<Ndbc>("PNSB1"));
    // Closed, the next click on empty map clears.
    rig.harness.click(beside(pensacola, -40));
    CHECK(not rig.state().selection()->active());
  }

  // A click on a station still selects it as it closes the popup.
  QObject* const popover = popup_named(rig.harness, "popover");
  open_popup(*popover);
  rig.harness.click(beside(buoy, 3));
  CHECK(wait_until_closed(*popover));
  CHECK(rig.selected() == ref<Ndbc>("PNSB1"));

  QObject* const tip = popup_named(rig.harness, "toolTip");
  open_popup(*tip);
  rig.harness.click(beside(pensacola, -40));
  CHECK(not rig.state().selection()->active());
}

// What the overlay heard of a press that never reached the map does not
// hold a later click.
TEST_CASE("a press inside a popover leaves the next click on the map its own",
          "[map-pointer]") {
  const mov::test::ScratchDir dir;
  AreaRig rig{dir.path()};
  rig.harness.click(beside(buoy, 3));
  REQUIRE(rig.selected() == ref<Ndbc>("PNSB1"));
  QObject* const popover = popup_named(rig.harness, "popover");
  open_popup(*popover);
  rig.harness.click(*part(*popover, "contentItem"));
  REQUIRE(is_open(*popover));
  // The press is forgotten with the next turn of the event loop.
  const QObject* const area = rig.harness.find_object(QStringLiteral("area"));
  REQUIRE(area != nullptr);
  REQUIRE(mov::test::drive_until(
      [area] { return not area->property("popupAtPress").toBool(); },
      std::chrono::seconds{5}));
  REQUIRE(QMetaObject::invokeMethod(popover, "close"));
  REQUIRE(wait_until_closed(*popover));

  rig.harness.click(beside(pensacola, -40));
  CHECK(not rig.state().selection()->active());
}

TEST_CASE("the pointer over a marker hovers its station with a pointing hand",
          "[map-pointer]") {
  const mov::test::ScratchDir dir;
  AreaRig rig{dir.path()};
  CHECK(rig.cursor() == Qt::ArrowCursor);

  rig.harness.hover(beside(buoy, 3));
  CHECK(rig.hovered() == ref<Ndbc>("PNSB1"));
  CHECK(rig.cursor() == Qt::PointingHandCursor);
  CHECK(rig.state().mapMarks()->hovered().name ==
        QStringLiteral("Pensacola buoy"));
  rig.harness.hover(beside(buoy, 0));  // the overlap: the gauge
  CHECK(rig.hovered() == ref<Coops>("8729840"));

  rig.harness.hover(beside(pensacola, -40));
  CHECK(not rig.hovered());
  CHECK(rig.cursor() == Qt::ArrowCursor);

  // Leaving the window leaves the station.
  rig.harness.hover(beside(pensacola, 0));
  CHECK(rig.hovered() == ref<Coops>("8729840"));
  rig.harness.hover(QPointF{-1, -1});
  CHECK(not rig.hovered());
  CHECK(not rig.state().selection()->active());
}

TEST_CASE("a panel over a marker keeps clicks and hovers from it",
          "[map-pointer]") {
  const mov::test::ScratchDir dir;
  AreaRig rig{dir.path(), true};

  rig.harness.hover(beside(buoy, 3));
  CHECK(not rig.hovered());
  rig.harness.click(beside(buoy, 3));
  CHECK(not rig.state().selection()->active());

  // Beside the panel, the map still answers: Dauphin Island, west of it.
  const mov::core::Location dauphin = mov::test::location(30.25, -88.075);
  rig.harness.click(view.pixel_of(dauphin));
  CHECK(rig.selected() == ref<Coops>("8735180"));
}

TEST_CASE("a Shift click compares the station and leaves the selection",
          "[map-pointer]") {
  const mov::test::ScratchDir dir;
  AreaRig rig{dir.path()};
  rig.harness.click(beside(buoy, 0));
  REQUIRE(rig.selected() == ref<Coops>("8729840"));

  rig.harness.click(beside(buoy, 3), Qt::LeftButton, Qt::ShiftModifier);
  CHECK(rig.state().compare().set().slot_of(ref<Ndbc>("PNSB1")).has_value());
  CHECK(rig.selected() == ref<Coops>("8729840"));
  rig.harness.click(beside(buoy, 3), Qt::LeftButton, Qt::ShiftModifier);
  CHECK_FALSE(rig.state().compare().set().slot_of(ref<Ndbc>("PNSB1")));

  // On empty map it does nothing.
  rig.harness.click(beside(pensacola, -40), Qt::LeftButton, Qt::ShiftModifier);
  CHECK(rig.selected() == ref<Coops>("8729840"));
}
