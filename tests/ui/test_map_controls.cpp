// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The map's controls and scale bar (src/ui/qml/MapControls.qml,
// ScaleBar.qml; docs/gui-design.md §5.6) on the composition's AppState,
// without the map: the basemap picker's rows, what each button asks of
// Main.qml, the zoom buttons at the map's limits, the column's width
// (Tokens.mapControlsWidth), and the scale bar showing MapScale. The map's
// keys and Reset on a real map are in test_map_keys.cpp (label gui).

#include <QList>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <ranges>

#include "control_checklist.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/map_scale.hpp"
#include "mov/app/map_settings.hpp"
#include "mov/app/settings_page.hpp"
#include "mov/app/to_list.hpp"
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

/// Opens the basemap picker with a click.
QObject& open_picker(ControlsRig& rig) {
  rig.harness.click(*item_named(rig.harness, "basemapButton"));
  QObject* const menu = popup_named(rig.harness, "basemapMenu");
  REQUIRE(wait_until_opened(*menu));
  return *menu;
}

/// The texts of the open menu's rows, "-" for a separator.
QStringList rows_of(QObject& menu) {
  return mov::app::to_list(container_items(menu) |
                           std::views::transform([](const QQuickItem* row) {
                             return row->inherits("QQuickMenuSeparator")
                                        ? QStringLiteral("-")
                                        : row->property("text").toString();
                           }));
}

/// The row of the style menu (open) that reads `text`.
QQuickItem* style_row(ControlsRig& rig, const char* text) {
  const QList<QQuickItem*> rows =
      container_items(*popup_named(rig.harness, "basemapMenu"));
  const auto row = std::ranges::find_if(rows, [text](const QQuickItem* item) {
    return item->property("text").toString() == QString::fromUtf8(text);
  });
  INFO("row " << text);
  REQUIRE(row != rows.end());
  return *row;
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

TEST_CASE("The style menu lists the theme's and every style, Labels under its",
          "[ui][map_controls]") {
  const ScratchDir dir;
  ControlsRig rig{dir.path()};
  QObject& menu = open_picker(rig);
  // A separator before each service's; the names are those of Settings'
  // picker, but for Labels, a check box under Satellite.
  CHECK(rows_of(menu) ==
        QStringList{QStringLiteral("Follow the theme"), QStringLiteral("-"),
                    QStringLiteral("Light"), QStringLiteral("Dark"),
                    QStringLiteral("Color"), QStringLiteral("-"),
                    QStringLiteral("Mapbox"), QStringLiteral("Mapbox Streets"),
                    QStringLiteral("Mapbox Outdoors"),
                    QStringLiteral("Mapbox Satellite"),
                    QStringLiteral("Labels")});
  QStringList names = rows_of(menu);
  names.removeAll(QStringLiteral("-"));
  names.removeLast();
  CHECK(mov::app::SettingsPage::basemapNames() == names);
  // A first run follows the theme.
  CHECK(checked(*style_row(rig, "Follow the theme")));
  CHECK_FALSE(checked(*style_row(rig, "Color")));
  const QString tree = rig.harness.accessibility_tree();
  INFO(tree.toStdString());
  CHECK(tree.contains(
      QStringLiteral("RadioButton \"Mapbox Satellite\"\n"
                     "    CheckBox \"Satellite labels\" checked disabled\n")));
}

TEST_CASE("The picker's button says what it opens, as Settings does",
          "[ui][map_controls]") {
  const ScratchDir dir;
  const ControlsRig rig{dir.path()};
  const QQuickItem* const button = item_named(rig.harness, "basemapButton");
  CHECK(button->property("text").toString() == QStringLiteral("Map style"));
}

// Decision 162: one tries the styles one after the other.
TEST_CASE("The style menu stays open on a pick, and checks the one picked",
          "[ui][map_controls]") {
  const ScratchDir dir;
  ControlsRig rig{dir.path()};
  const QObject& menu = open_picker(rig);
  const mov::app::MapSettings& settings = rig.map_settings();
  const auto opened = [&menu] { return menu.property("opened").toBool(); };

  rig.harness.click(*style_row(rig, "Color"));
  CHECK(settings.shown() == mov::view::Basemap::liberty);
  CHECK(checked(*style_row(rig, "Color")));
  CHECK_FALSE(checked(*style_row(rig, "Follow the theme")));
  CHECK(opened());
  // Picked again, it is picked still.
  rig.harness.click(*style_row(rig, "Color"));
  CHECK(settings.chosenIndex() == 2);
  CHECK(checked(*style_row(rig, "Color")));
  rig.harness.click(*style_row(rig, "Dark"));
  CHECK(settings.shown() == mov::view::Basemap::dark);
  CHECK_FALSE(checked(*style_row(rig, "Color")));
  rig.harness.click(*style_row(rig, "Follow the theme"));
  CHECK(settings.chosenIndex() == -1);
  CHECK(settings.shown() == mov::view::Basemap::positron);
  CHECK(opened());

  SECTION("a press beside it closes it") {
    rig.harness.press(QPointF{5, 5});
    CHECK(wait_until_closed(menu));
  }
  SECTION("its button closes it") {
    rig.harness.click(*item_named(rig.harness, "basemapButton"));
    CHECK(wait_until_closed(menu));
  }
  SECTION("Escape closes it, with the focus back on its button") {
    rig.harness.press_key(Qt::Key_Escape);
    CHECK(wait_until_closed(menu));
    CHECK(item_named(rig.harness, "basemapButton")->hasActiveFocus());
  }
}

TEST_CASE("Satellite and its labels, in one opening with the mouse",
          "[ui][map_controls]") {
  const ScratchDir dir;
  ControlsRig rig{dir.path()};
  const QObject& menu = open_picker(rig);
  const mov::app::MapSettings& settings = rig.map_settings();
  QQuickItem* const labels = style_row(rig, "Labels");
  // On at first, but of nothing yet.
  CHECK(checked(*labels));
  CHECK_FALSE(labels->isEnabled());
  rig.harness.click(*labels);
  CHECK(settings.satelliteLabels());

  // Enabled by the pick, not by its tiles: there is no token here, so
  // OpenFreeMap is shown.
  rig.harness.click(*style_row(rig, "Mapbox Satellite"));
  CHECK(settings.chosenIndex() == settings.satelliteRow());
  CHECK(settings.fallback());
  CHECK(labels->isEnabled());
  rig.harness.click(*labels);
  CHECK_FALSE(settings.satelliteLabels());
  CHECK_FALSE(checked(*labels));
  CHECK(settings.chosenIndex() == settings.satelliteRow());
  rig.harness.click(*labels);
  CHECK(settings.satelliteLabels());
  CHECK(checked(*labels));

  // Over another style they keep what they were.
  rig.harness.click(*labels);
  rig.harness.click(*style_row(rig, "Light"));
  CHECK_FALSE(labels->isEnabled());
  CHECK_FALSE(checked(*labels));
  CHECK(menu.property("opened").toBool());
}

TEST_CASE("Satellite and its labels, in one opening with the keys",
          "[ui][map_controls]") {
  const ScratchDir dir;
  ControlsRig rig{dir.path()};
  const mov::app::MapSettings& settings = rig.map_settings();
  QObject* const menu = popup_named(rig.harness, "basemapMenu");
  open_from_keyboard(rig.harness, *item_named(rig.harness, "basemapButton"),
                     *menu);
  QQuickItem* const satellite = style_row(rig, "Mapbox Satellite");
  QQuickItem* const labels = style_row(rig, "Labels");
  // Past the separators: the theme's, three of OpenFreeMap's, four of Mapbox's.
  for (int row = 0; row < 8; ++row) {
    rig.harness.press_key(Qt::Key_Down);
  }
  REQUIRE(satellite->hasActiveFocus());
  CHECK(focus_ring_shown(*satellite));
  // Disabled, Labels is passed over.
  rig.harness.press_key(Qt::Key_Down);
  CHECK(satellite->hasActiveFocus());

  for (const ActivationKey& key : activation_keys) {
    INFO("key " << key.name);
    press(rig.harness, key);
    CHECK(settings.chosenIndex() == settings.satelliteRow());
    CHECK(satellite->hasActiveFocus());
    CHECK(focus_ring_shown(*satellite));
  }
  rig.harness.press_key(Qt::Key_Down);
  REQUIRE(labels->hasActiveFocus());
  // Around its box, not its row.
  CHECK(item_in(*part(*labels, "indicator"), "focusRing")->isVisible());
  for (const ActivationKey& key : activation_keys) {
    INFO("key " << key.name);
    const bool on = settings.satelliteLabels();
    press(rig.harness, key);
    CHECK(settings.satelliteLabels() != on);
    CHECK(labels->hasActiveFocus());
  }
  rig.harness.press_key(Qt::Key_Up);
  CHECK(satellite->hasActiveFocus());
  CHECK(menu->property("opened").toBool());
  rig.harness.press_key(Qt::Key_Escape);
  CHECK(wait_until_closed(*menu));
  CHECK(item_named(rig.harness, "basemapButton")->hasActiveFocus());

  // Opened again, it starts at its first row.
  open_from_keyboard(rig.harness, *item_named(rig.harness, "basemapButton"),
                     *menu);
  CHECK_FALSE(satellite->hasActiveFocus());
  rig.harness.press_key(Qt::Key_Down);
  CHECK(style_row(rig, "Follow the theme")->hasActiveFocus());
}

TEST_CASE("The arrow keys go on from the row the mouse is on",
          "[ui][map_controls]") {
  const ScratchDir dir;
  ControlsRig rig{dir.path()};
  static_cast<void>(open_picker(rig));
  QQuickItem* const color = style_row(rig, "Color");
  rig.harness.hover(*color);
  REQUIRE(color->hasActiveFocus());
  CHECK_FALSE(focus_ring_shown(*color));
  rig.harness.press_key(Qt::Key_Up);
  CHECK(style_row(rig, "Dark")->hasActiveFocus());
  CHECK(focus_ring_shown(*style_row(rig, "Dark")));
  // Picked with the mouse, the row is where the keys go on, too.
  rig.harness.click(*style_row(rig, "Light"));
  rig.harness.press_key(Qt::Key_Up);
  CHECK(style_row(rig, "Follow the theme")->hasActiveFocus());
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
