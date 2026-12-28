// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The map's controls and scale bar (src/ui/qml/MapControls.qml,
// ScaleBar.qml; docs/gui-design.md §5.6) on the composition's AppState,
// without the map: the basemap picker's rows, what each button asks of
// Main.qml, the zoom buttons at the map's limits, the column's width
// (Tokens.mapControlsWidth), and the scale bar showing MapScale. The map's
// keys and Reset on a real map are in test_map_keys.cpp (label gui).

#include <QMetaObject>
#include <QObject>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <utility>

#include "control_checklist.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/map_scale.hpp"
#include "mov/app/map_settings.hpp"
#include "mov/app/settings_page.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/application.hpp"
#include "mov/view/basemap.hpp"

using namespace mov::test;

namespace {

/// MapControls and ScaleBar as Main.qml places them, counting what the
/// buttons ask.
const QByteArray controls_in_window = R"(
import QtQuick
import MetOceanViewer
import MetOceanViewer.Design
Item {
    id: root
    required property AppState appState
    property int resets: 0
    property int zoomIns: 0
    property int zoomOuts: 0
    property alias canZoomIn: controls.canZoomIn
    property alias controlsFit: controls.visible
    property alias barHasPlace: bar.hasPlace
    width: 800
    height: 600
    MapControls {
        id: controls
        objectName: "mapControls"
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Tokens.space4
        mapSettings: root.appState.mapSettings
        focusFallback: map
        onResetRequested: root.resets += 1
        onZoomInRequested: root.zoomIns += 1
        onZoomOutRequested: root.zoomOuts += 1
    }
    ScaleBar {
        id: bar
        objectName: "scaleBar"
        anchors.right: controls.left
        anchors.bottom: controls.bottom
        mapScale: root.appState.mapScale
    }
    Item {
        id: map
        objectName: "map"
    }
}
)";

struct ControlsRig {
  explicit ControlsRig(const std::filesystem::path& dir)
      : root{mov::app::AppServicesOptions::in_directory(dir),
             mov::ui::NoMapboxCheck{}} {
    static_cast<void>(require_loaded(harness.load_source(
        controls_in_window,
        {{QStringLiteral("appState"),
          QVariant::fromValue(static_cast<QObject*>(&root.state()))}})));
    REQUIRE(harness.show());
  }

  [[nodiscard]] int counter(const char* name) const {
    return harness.root().property(name).toInt();
  }
  [[nodiscard]] mov::app::MapSettings& map_settings() {
    return *root.state().mapSettings();
  }

  mov::ui::CompositionRoot root;
  QuickHarness harness;
};

/// Row `index` of `menu` (open).
QQuickItem* menu_row(QObject& menu, int index) {
  QQuickItem* row = nullptr;
  REQUIRE(QMetaObject::invokeMethod(
      &menu, "itemAt", Q_RETURN_ARG(QQuickItem*, row), Q_ARG(int, index)));
  REQUIRE(row != nullptr);
  return row;
}

/// Opens the basemap picker with a click.
QObject& open_picker(ControlsRig& rig) {
  rig.harness.click(*item_named(rig.harness, "basemapButton"));
  QObject* const menu = popup_named(rig.harness, "basemapMenu");
  REQUIRE(wait_until_opened(*menu));
  return *menu;
}

bool checked(const QQuickItem& row) { return row.property("checked").toBool(); }

}  // namespace

TEST_CASE("A second click on its button closes the basemap picker",
          "[ui][map_controls]") {
  const ScratchDir dir;
  ControlsRig rig{dir.path()};
  check_clicks_toggle(rig.harness, *item_named(rig.harness, "basemapButton"),
                      *popup_named(rig.harness, "basemapMenu"));
  check_popup_gap(rig.harness, *item_named(rig.harness, "basemapButton"),
                  *popup_named(rig.harness, "basemapMenu"));
}

TEST_CASE("The basemap picker lists the theme's and every basemap",
          "[ui][map_controls]") {
  const ScratchDir dir;
  ControlsRig rig{dir.path()};
  QObject& menu = open_picker(rig);
  // Follow the theme, then the basemaps in table order, a separator before
  // each service's.
  REQUIRE(menu.property("count").toInt() ==
          1 + static_cast<int>(mov::view::every_basemap_service.size() +
                               mov::view::basemap_table.size()));
  const auto is_separator = [&menu](int index) {
    return menu_row(menu, index)->inherits("QQuickMenuSeparator");
  };
  CHECK(is_separator(1));
  CHECK(is_separator(5));
  CHECK(menu_row(menu, 0)->property("text").toString() ==
        QStringLiteral("Follow the theme"));
  CHECK(menu_row(menu, 2)->property("text").toString() ==
        QStringLiteral("Positron"));
  CHECK(menu_row(menu, 4)->property("text").toString() ==
        QStringLiteral("Liberty"));
  for (const auto& [index, name] :
       {std::pair{6, "Mapbox"}, std::pair{7, "Mapbox Streets"},
        std::pair{8, "Mapbox Outdoors"}, std::pair{9, "Mapbox Satellite"},
        std::pair{10, "Mapbox Satellite with labels"}}) {
    CHECK_FALSE(is_separator(index));
    CHECK(menu_row(menu, index)->property("text").toString() ==
          QString::fromUtf8(name));
  }
  // The names are those of Settings' picker, which has no separators.
  QStringList names = mov::app::MapSettings::basemapNames();
  names.prepend(QStringLiteral("Follow the theme"));
  CHECK(rig.root.state().settingsPage()->basemapNames() == names);
  // A first run follows the theme.
  CHECK(checked(*menu_row(menu, 0)));
  CHECK_FALSE(checked(*menu_row(menu, 4)));
}

TEST_CASE("The picker's button says what it opens, as Settings does",
          "[ui][map_controls]") {
  const ScratchDir dir;
  const ControlsRig rig{dir.path()};
  const QQuickItem* const button = item_named(rig.harness, "basemapButton");
  CHECK(button->property("text").toString() == QStringLiteral("Map style"));
}

TEST_CASE("A basemap picked stays checked, alone, even picked again",
          "[ui][map_controls]") {
  const ScratchDir dir;
  ControlsRig rig{dir.path()};
  QObject& menu = open_picker(rig);
  rig.harness.click(*menu_row(menu, 4));  // Liberty
  REQUIRE(wait_until_closed(menu));
  CHECK(rig.map_settings().shown() == mov::view::Basemap::liberty);
  CHECK(rig.map_settings().chosenIndex() == 2);

  // Picked again: still Liberty, still checked (the click toggles the row).
  open_picker(rig);
  CHECK(checked(*menu_row(menu, 4)));
  CHECK_FALSE(checked(*menu_row(menu, 0)));
  rig.harness.click(*menu_row(menu, 4));
  REQUIRE(wait_until_closed(menu));
  open_picker(rig);
  CHECK(checked(*menu_row(menu, 4)));
  CHECK(rig.map_settings().chosenIndex() == 2);

  // Back to the theme's.
  rig.harness.click(*menu_row(menu, 0));
  REQUIRE(wait_until_closed(menu));
  CHECK(rig.map_settings().chosenIndex() == -1);
  CHECK(rig.map_settings().shown() == mov::view::Basemap::positron);
  open_picker(rig);
  CHECK(checked(*menu_row(menu, 0)));
  CHECK_FALSE(checked(*menu_row(menu, 4)));
}

TEST_CASE("Reset and the zoom buttons ask the map", "[ui][map_controls]") {
  const ScratchDir dir;
  ControlsRig rig{dir.path()};
  rig.harness.click(*item_named(rig.harness, "resetViewButton"));
  CHECK(rig.counter("resets") == 1);
  rig.harness.click(*item_named(rig.harness, "zoomInButton"));
  rig.harness.click(*item_named(rig.harness, "zoomInButton"));
  CHECK(rig.counter("zoomIns") == 2);
  rig.harness.click(*item_named(rig.harness, "zoomOutButton"));
  CHECK(rig.counter("zoomOuts") == 1);

  // At the map's deepest zoom, Zoom in is disabled.
  REQUIRE(rig.harness.root().setProperty("canZoomIn", false));
  QQuickItem* const zoom_in = item_named(rig.harness, "zoomInButton");
  CHECK_FALSE(zoom_in->isEnabled());
  rig.harness.click(*zoom_in);
  CHECK(rig.counter("zoomIns") == 2);
}

TEST_CASE("The controls' column is Tokens.mapControlsWidth wide",
          "[ui][map_controls]") {
  const ScratchDir dir;
  ControlsRig rig{dir.path()};
  const double width = token(rig.harness, "mapControlsWidth").toDouble();
  const QQuickItem* const controls = item_named(rig.harness, "mapControls");
  CHECK(controls->width() == width);
  // Each button sits inside the column.
  for (const char* const name :
       {"basemapButton", "resetViewButton", "zoomInButton", "zoomOutButton"}) {
    INFO(name);
    const QQuickItem* const button = item_named(rig.harness, name);
    const QRectF box = button->mapRectToItem(
        controls, QRectF{0, 0, button->width(), button->height()});
    CHECK(box.left() >= 0.0);
    CHECK(box.right() <= width);
  }
}

TEST_CASE("The scale bar shows MapScale's distance and length",
          "[ui][map_controls]") {
  const ScratchDir dir;
  ControlsRig rig{dir.path()};
  QQuickItem* const bar = item_named(rig.harness, "scaleBar");
  // Nothing measured yet: hidden.
  CHECK_FALSE(bar->isVisible());

  mov::app::MapScale& scale = *rig.root.state().mapScale();
  const int room = bar->property("room").toInt();
  scale.measure(378'403.36, room);  // 200 km, 0.53 of the room
  CHECK(bar->isVisible());
  CHECK(item_named(rig.harness, "scaleLabel")->property("text").toString() ==
        QStringLiteral("200 km"));
  CHECK(item_named(rig.harness, "scaleBarLine")->width() ==
        Catch::Approx(room * 200'000 / 378'403.36));

  // English units: miles.
  rig.root.state().displaySetting()->chooseUnits(1);
  CHECK(item_named(rig.harness, "scaleLabel")->property("text").toString() ==
        QStringLiteral("200 mi"));
}

// docs/chart-design.md §7.1: with no room beside the Details card the
// column hides, whatever it was doing.
TEST_CASE("The controls hide: the focus goes to the map, the menu closes",
          "[ui][map_controls]") {
  const ScratchDir dir;
  ControlsRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  QObject& root = harness.root();

  SECTION("with the focus on a button") {
    QQuickItem* const zoom = item_named(harness, "zoomInButton");
    zoom->forceActiveFocus(Qt::TabFocusReason);
    REQUIRE(zoom->hasActiveFocus());
    REQUIRE(root.setProperty("controlsFit", false));
    CHECK(item_named(harness, "map")->hasActiveFocus());
    // Shown again, they do not take it back.
    REQUIRE(root.setProperty("controlsFit", true));
    CHECK(item_named(harness, "map")->hasActiveFocus());
  }
  SECTION("with the basemap menu open") {
    const QObject& menu = open_picker(rig);
    REQUIRE(root.setProperty("controlsFit", false));
    CHECK(wait_until_closed(menu));
    CHECK(item_named(harness, "map")->hasActiveFocus());
  }
  SECTION("with the basemap menu open from the keyboard") {
    QQuickItem* const button = item_named(harness, "basemapButton");
    button->forceActiveFocus(Qt::TabFocusReason);
    harness.press_key(Qt::Key_Space);
    QObject* const menu = popup_named(harness, "basemapMenu");
    REQUIRE(wait_until_opened(*menu));
    REQUIRE_FALSE(button->hasActiveFocus());
    REQUIRE(root.setProperty("controlsFit", false));
    CHECK(wait_until_closed(*menu));
    CHECK(item_named(harness, "map")->hasActiveFocus());
  }
  SECTION("with the focus elsewhere: it stays") {
    QQuickItem* const map = item_named(harness, "map");
    map->forceActiveFocus();
    REQUIRE(root.setProperty("controlsFit", false));
    CHECK(map->hasActiveFocus());
  }
}

TEST_CASE("The scale bar hides where it has no place", "[ui][map_controls]") {
  const ScratchDir dir;
  ControlsRig rig{dir.path()};
  const QQuickItem* const bar = item_named(rig.harness, "scaleBar");
  rig.root.state().mapScale()->measure(378'403.36,
                                       bar->property("room").toInt());
  REQUIRE(bar->isVisible());
  REQUIRE(rig.harness.root().setProperty("barHasPlace", false));
  CHECK_FALSE(bar->isVisible());
  REQUIRE(rig.harness.root().setProperty("barHasPlace", true));
  CHECK(bar->isVisible());
}
