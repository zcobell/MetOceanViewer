// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house SwatchMenu (src/ui/qml/design/SwatchMenu.qml; docs/gui-design.md
// §6.4): a menu of colors, by pointer and by keys.

#include <QByteArray>
#include <QColor>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

// Eight colors in rows of four, then a row.
const QByteArray button_with_swatches = R"(
  Button {
    id: opener
    objectName: "opener"
    text: "Color"
    onClicked: swatches.toggle()

    SwatchMenu {
      id: swatches

      objectName: "menu"
      y: parent.height
      title: "Color"
      colors: ["#c00000", "#00c000", "#0000c0", "#c0c000", "#00c0c0", "#c000c0", "#808080", "#c08040"]
      names: ["Red", "Green", "Blue", "Yellow", "Teal", "Pink", "Gray", "Brown"]
      property string log: ""
      chosen: 1
      onPicked: index => {
        swatches.log += index + ";";
        swatches.chosen = index;
      }
      MenuRow {
        objectName: "own"
        text: "Own color…"
        onTriggered: swatches.log += "own;"
      }
    }
  }
)";

QQuickItem& swatch(const QuickHarness& harness, int index) {
  return *container_item(*popup_named(harness, "menu"), index);
}

QString log(const QuickHarness& harness) {
  return popup_named(harness, "menu")->property("log").toString();
}

void open_menu(QuickHarness& harness) {
  open_from_keyboard(harness, *item_named(harness, "opener"),
                     *popup_named(harness, "menu"));
}

}  // namespace

TEST_CASE("A SwatchMenu's colors are radio buttons with names",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_swatches));
  open_menu(harness);
  const std::string tree = harness.accessibility_tree().toStdString();
  INFO(tree);
  CHECK(tree.contains("RadioButton \"Red\"\n"));
  CHECK(tree.contains("RadioButton \"Green\" checked\n"));
  CHECK(tree.contains("RadioButton \"Pink\"\n"));
  CHECK(tree.contains("MenuItem \"Own color…\""));
  check_target_size(swatch(harness, 0));
  // Rows of four, the declared row under them.
  CHECK(swatch(harness, 3).y() == swatch(harness, 0).y());
  CHECK(swatch(harness, 4).x() == swatch(harness, 0).x());
  CHECK(swatch(harness, 4).y() > swatch(harness, 0).y());
  CHECK(swatch(harness, 8).x() == swatch(harness, 0).x());
  CHECK(swatch(harness, 8).y() > swatch(harness, 4).y());
}

TEST_CASE("The arrow keys move over a SwatchMenu's colors as they stand",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_swatches));
  open_menu(harness);
  harness.press_key(Qt::Key_Down);
  const auto on = [&](int index) {
    INFO("swatch " << index);
    CHECK(swatch(harness, index).hasActiveFocus());
    CHECK(focus_ring_shown(swatch(harness, index)));
  };
  on(0);
  harness.press_key(Qt::Key_Right);
  on(1);
  harness.press_key(Qt::Key_Down);
  on(5);
  harness.press_key(Qt::Key_Left);
  on(4);
  harness.press_key(Qt::Key_Up);
  on(0);
  harness.press_key(Qt::Key_Up);  // nothing there
  on(0);
  // The last of its row.
  for (int i = 0; i < 5; ++i) {
    harness.press_key(Qt::Key_Right);
  }
  on(3);
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  CHECK(log(harness) == QStringLiteral("3;"));
  CHECK(wait_until_closed(*popup_named(harness, "menu")));
  CHECK(popup_named(harness, "menu")->property("chosen").toInt() == 3);
  CHECK(item_named(harness, "opener")->hasActiveFocus());
}

TEST_CASE("From a SwatchMenu's last colors Down goes to the row under them",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_swatches));
  open_menu(harness);
  // It shows all of its rows, so nothing scrolls on the way.
  const QQuickItem* const grid =
      part(*popup_named(harness, "menu"), "contentItem");
  CHECK(grid->height() == grid->property("contentHeight").toDouble());
  harness.press_key(Qt::Key_Down);
  harness.press_key(Qt::Key_Down);
  harness.press_key(Qt::Key_Right);
  harness.press_key(Qt::Key_Down);
  CHECK(item_named(harness, "own")->hasActiveFocus());
  harness.press_key(Qt::Key_Return);
  CHECK(log(harness) == QStringLiteral("own;"));
}

TEST_CASE("A click takes a SwatchMenu's color", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_swatches));
  harness.click(*item_named(harness, "opener"));
  REQUIRE(wait_until_opened(*popup_named(harness, "menu")));
  harness.click(swatch(harness, 4));
  CHECK(log(harness) == QStringLiteral("4;"));
  CHECK(wait_until_closed(*popup_named(harness, "menu")));
  // The chosen one again: it stays the chosen one.
  harness.click(*item_named(harness, "opener"));
  REQUIRE(wait_until_opened(*popup_named(harness, "menu")));
  harness.click(swatch(harness, 4));
  CHECK(wait_until_closed(*popup_named(harness, "menu")));
  CHECK(swatch(harness, 4).property("checked").toBool());
}
