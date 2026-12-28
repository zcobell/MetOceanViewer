// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house MenuField (src/ui/qml/design/MenuField.qml; docs/gui-design.md
// §6.4) over app's MenuListModel: the checklist, the popup opened from the
// keyboard and the mouse, typing to filter, the arrows, Enter and Escape,
// the group headings, the rows hidden until asked, and a field without a
// filter.

#include <QByteArray>
#include <QMetaObject>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>
#include <utility>

#include "control_checklist.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/view/menu_rows.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

/// Nine USGS-like series in three groups, the last with no recent data;
/// Discharge chosen.
mov::view::Menu series_menu() {
  const auto row = [](const char* label, const char* code, const char* group,
                      bool dormant = false) {
    return mov::view::MenuRow{.label = label,
                              .detail = std::string{code} + " · ft",
                              .group = group,
                              .dormant = dormant};
  };
  return {
      .rows = {row("Gage height", "00065", "Water level and flow"),
               row("Discharge", "00060", "Water level and flow"),
               row("Gage height, tailwater", "00065", "Water level and flow"),
               row("Temperature, water", "00010", "Water quality"),
               row("Specific conductance", "00095", "Water quality"),
               row("Dissolved oxygen", "00300", "Water quality"),
               row("pH", "00400", "Water quality"),
               row("Turbidity", "63680", "Water quality"),
               row("Air temperature", "00020", "No data in 30 days", true)},
      .chosen = 1};
}

/// The field over `model`, counting choices on the root, then a button.
const QByteArray field_then_button = R"(
import QtQuick
import MetOceanViewer.Design
Item {
  id: root
  width: 480
  height: 600
  required property var menu
  property int clicks: 0
  property int lastRow: -1
  MenuField {
    objectName: "field"
    width: 300
    label: "Parameter"
    model: root.menu
    text: root.menu.chosenLabel
    filterPlaceholder: "Filter 9 parameters"
    onActivated: row => {
      root.clicks += 1;
      root.lastRow = row;
    }
  }
  Button {
    objectName: "after"
    x: 320
    text: "Apply"
  }
}
)";

struct Rig {
  Rig() {
    model.set_menu(series_menu());
    static_cast<void>(require_loaded(harness.load_source(
        field_then_button,
        {{QStringLiteral("menu"),
          QVariant::fromValue(static_cast<QObject*>(&model))}})));
    REQUIRE(harness.show());
  }

  [[nodiscard]] QQuickItem* field() const {
    return item_named(harness, "field");
  }
  [[nodiscard]] QObject* popup() const {
    auto* const found =
        field()->findChild<QObject*>(QStringLiteral("menuFieldPopup"));
    REQUIRE(found != nullptr);
    return found;
  }
  [[nodiscard]] QQuickItem* list() const {
    auto* const found =
        field()->findChild<QQuickItem*>(QStringLiteral("menuFieldList"));
    REQUIRE(found != nullptr);
    return found;
  }
  [[nodiscard]] QQuickItem* filter() const {
    auto* const found =
        field()->findChild<QQuickItem*>(QStringLiteral("menuFieldFilter"));
    REQUIRE(found != nullptr);
    return found;
  }
  [[nodiscard]] int highlighted() const {
    return popup()->property("highlight").toInt();
  }
  [[nodiscard]] int last_row() const {
    return harness.root().property("lastRow").toInt();
  }
  void open_by_keyboard() { open_from_keyboard(harness, *field(), *popup()); }
  void type(const QString& characters) {
    for (const QChar character : characters) {
      harness.press_key(static_cast<Qt::Key>(character.toUpper().unicode()),
                        Qt::NoModifier, QString{character});
    }
  }

  // The model outlives the harness, which holds it.
  mov::app::MenuListModel model;
  QuickHarness harness;
};

}  // namespace

TEST_CASE("MenuField is a combo box named by its label and choice",
          "[ui][controls]") {
  const Rig rig;
  CHECK(rig.harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  ComboBox \"Parameter: Discharge\"\n"
        "  Button \"Apply\"\n");
}

TEST_CASE("Tab reaches a MenuField, the ring on keyboard focus",
          "[ui][controls]") {
  Rig rig;
  check_tab_order_and_ring(rig.harness, *rig.field(),
                           *item_named(rig.harness, "after"));
}

TEST_CASE("A MenuField's popup: groups, the chosen row, the filter focused",
          "[ui][controls]") {
  Rig rig;
  rig.open_by_keyboard();
  check_drawn_in_window(rig.harness, *rig.popup());
  CHECK(rig.filter()->hasActiveFocus());
  // The chosen row is highlighted at first; the dormant one is hidden
  // behind its own row.
  CHECK(rig.highlighted() == 1);
  CHECK(rig.list()->property("count").toInt() == 8);
  const QString tree = rig.harness.accessibility_tree();
  INFO(tree.toStdString());
  CHECK(tree.contains(QStringLiteral("Heading \"Water level and flow\"")));
  CHECK(tree.contains(QStringLiteral("Heading \"Water quality\"")));
  CHECK(tree.contains(QStringLiteral("ListItem \"Discharge\" selected")));
  CHECK(tree.contains(
      QStringLiteral("Button \"Show 1 more: No data in 30 days\"")));
  CHECK(tree.contains(QStringLiteral("EditableText \"Filter 9 parameters\"")));
}

TEST_CASE("A MenuField: typing filters, the arrows move, Enter chooses",
          "[ui][controls]") {
  Rig rig;
  rig.open_by_keyboard();
  rig.type(QStringLiteral("temp"));
  CHECK(rig.model.filter() == QStringLiteral("temp"));
  // Typing finds the dormant row too.
  CHECK(rig.list()->property("count").toInt() == 2);
  CHECK(rig.highlighted() == 0);
  rig.harness.press_key(Qt::Key_Down);
  CHECK(rig.highlighted() == 1);
  rig.harness.press_key(Qt::Key_Down);  // no further
  CHECK(rig.highlighted() == 1);
  rig.harness.press_key(Qt::Key_Return);
  REQUIRE(wait_until_closed(*rig.popup()));
  CHECK(clicks(rig.harness.root()) == 1);
  // The whole list's row, not the filtered list's.
  CHECK(rig.last_row() == 8);
  // The focus is back on the field, its ring shown.
  CHECK(rig.field()->hasActiveFocus());
  CHECK(focus_ring_shown(*rig.field()));
}

TEST_CASE("A MenuField: Escape closes, choosing nothing; reopened, unfiltered",
          "[ui][controls]") {
  Rig rig;
  rig.open_by_keyboard();
  rig.type(QStringLiteral("ph"));
  CHECK(rig.list()->property("count").toInt() == 1);
  rig.harness.press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(*rig.popup()));
  CHECK(clicks(rig.harness.root()) == 0);
  CHECK(rig.field()->hasActiveFocus());
  rig.harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  REQUIRE(wait_until_opened(*rig.popup()));
  CHECK(rig.model.filter().isEmpty());
  CHECK(rig.list()->property("count").toInt() == 8);
}

TEST_CASE("A MenuField: a second click closes the list", "[ui][controls]") {
  Rig rig;
  check_clicks_toggle(rig.harness, *rig.field(), *rig.popup());
}

TEST_CASE("A MenuField: nothing matches says so", "[ui][controls]") {
  Rig rig;
  rig.open_by_keyboard();
  rig.type(QStringLiteral("xyz"));
  CHECK(rig.list()->property("count").toInt() == 0);
  const QQuickItem* const empty =
      rig.field()->findChild<QQuickItem*>(QStringLiteral("menuFieldEmpty"));
  REQUIRE(empty != nullptr);
  CHECK(empty->isVisible());
  CHECK(empty->property("text").toString() ==
        QStringLiteral("Nothing matches “xyz”"));
  // Enter on nothing chooses nothing.
  rig.harness.press_key(Qt::Key_Return);
  CHECK(clicks(rig.harness.root()) == 0);
}

TEST_CASE("A MenuField: the hidden rows' row shows them", "[ui][controls]") {
  Rig rig;
  rig.open_by_keyboard();
  // Down past the last row reaches it; Enter shows the hidden rows.
  for (int i = 0; i < 10; ++i) {
    rig.harness.press_key(Qt::Key_Down);
  }
  CHECK(rig.highlighted() == 8);
  rig.harness.press_key(Qt::Key_Return);
  CHECK(rig.model.showDormant());
  CHECK(rig.list()->property("count").toInt() == 9);
  CHECK(rig.popup()->property("visible").toBool());
}

TEST_CASE("A MenuField: a click on a row chooses it", "[ui][controls]") {
  Rig rig;
  rig.harness.click(*rig.field());
  REQUIRE(wait_until_opened(*rig.popup()));
  // Focus from the mouse: the field's ring stays hidden after.
  REQUIRE(drive_until(
      [&rig] {
        QQuickItem* row = nullptr;
        QMetaObject::invokeMethod(rig.list(), "itemAtIndex",
                                  Q_RETURN_ARG(QQuickItem*, row),
                                  Q_ARG(int, 4));
        return row != nullptr and row->height() > 0;
      },
      5s));
  QQuickItem* row = nullptr;
  REQUIRE(QMetaObject::invokeMethod(rig.list(), "itemAtIndex",
                                    Q_RETURN_ARG(QQuickItem*, row),
                                    Q_ARG(int, 4)));
  REQUIRE(row != nullptr);
  CHECK(row->property("text").toString() ==
        QStringLiteral("Specific conductance"));
  rig.harness.click(*row);
  REQUIRE(wait_until_closed(*rig.popup()));
  CHECK(rig.last_row() == 4);
  CHECK(rig.field()->hasActiveFocus());
  CHECK_FALSE(focus_ring_shown(*rig.field()));
}

TEST_CASE("A MenuField without a filter: the list takes the keys",
          "[ui][controls]") {
  mov::app::MenuListModel model;
  model.set_menu({.rows = {{.label = "MHHW", .detail = "", .group = "Tidal"},
                           {.label = "MLLW", .detail = "", .group = "Tidal"},
                           {.label = "NAVD88",
                            .detail = "",
                            .group = "Geodetic and station"}},
                  .chosen = 1});
  QuickHarness harness;
  static_cast<void>(require_loaded(harness.load_source(
      R"(
import QtQuick
import MetOceanViewer.Design
Item {
  id: root
  width: 400
  height: 400
  required property var menu
  property int lastRow: -1
  MenuField {
    objectName: "field"
    width: 160
    label: "Datum"
    model: root.menu
    text: root.menu.chosenLabel
    filterable: false
    onActivated: row => root.lastRow = row
  }
}
)",
      {{QStringLiteral("menu"),
        QVariant::fromValue(static_cast<QObject*>(&model))}})));
  REQUIRE(harness.show());
  QQuickItem* const field = item_named(harness, "field");
  auto* const popup =
      field->findChild<QObject*>(QStringLiteral("menuFieldPopup"));
  REQUIRE(popup != nullptr);
  open_from_keyboard(harness, *field, *popup);
  CHECK_FALSE(field->findChild<QQuickItem*>(QStringLiteral("menuFieldFilter"))
                  ->isVisible());
  auto* const list =
      field->findChild<QQuickItem*>(QStringLiteral("menuFieldList"));
  CHECK(list->hasActiveFocus());
  // The highlight starts at the chosen row.
  CHECK(popup->property("highlight").toInt() == 1);
  harness.press_key(Qt::Key_Down);
  CHECK(popup->property("highlight").toInt() == 2);
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  REQUIRE(wait_until_closed(*popup));
  CHECK(harness.root().property("lastRow").toInt() == 2);
}

TEST_CASE("A MenuField: Enter chooses the highlighted row, scrolled away",
          "[ui][controls]") {
  Rig rig;
  mov::view::Menu menu = series_menu();
  for (int i = 0; i < 40; ++i) {
    menu.rows.push_back(mov::view::MenuRow{
        .label = "More " + std::to_string(i), .detail = "", .group = "Other"});
  }
  rig.model.set_menu(std::move(menu));
  rig.open_by_keyboard();
  REQUIRE(rig.highlighted() == 1);
  // Scrolled to its end, the list has dropped the highlighted row's item.
  REQUIRE(QMetaObject::invokeMethod(rig.list(), "positionViewAtEnd"));
  static_cast<void>(drive_until([] { return false; }, 50ms));
  rig.harness.press_key(Qt::Key_Return);
  REQUIRE(wait_until_closed(*rig.popup()));
  CHECK(clicks(rig.harness.root()) == 1);
  CHECK(rig.last_row() == 1);
}

TEST_CASE("A MenuField open while its rows change starts over",
          "[ui][controls]") {
  Rig rig;
  rig.open_by_keyboard();
  rig.type(QStringLiteral("temp"));
  rig.harness.press_key(Qt::Key_Down);
  mov::view::Menu menu = series_menu();
  menu.rows.erase(menu.rows.begin());
  menu.chosen = 0;
  rig.model.set_menu(std::move(menu));
  // The model's filter is cleared with the rows: the field says the same,
  // and the chosen row is highlighted.
  CHECK(rig.model.filter().isEmpty());
  CHECK(rig.filter()->property("text").toString().isEmpty());
  CHECK(rig.highlighted() == 0);
}
