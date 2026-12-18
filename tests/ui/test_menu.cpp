// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house Menu, MenuRow and MenuSeparator (src/ui/qml/design/Menu.qml,
// MenuRow.qml, MenuSeparator.qml; docs/gui-design.md §6.4): the checklist
// with the menu opened from a button, the rows' parts, and the colors in
// both themes. Every test opens the menu, so the harness checks the rows'
// text.

#include <QObject>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "control_checklist.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

// A button that opens a menu: rows with an icon and a shortcut, a
// separator, a disabled row, a row with detail, a checkable row and a
// submenu. The menu logs each row triggered.
const QByteArray button_with_menu = R"(
  Button {
    objectName: "opener"
    text: "Session"
    onClicked: sessionMenu.open()

    Menu {
      id: sessionMenu

      objectName: "menu"
      y: parent.height
      property string log: ""

      MenuRow {
        objectName: "settings"
        glyph: Icons.settings
        text: "Settings"
        shortcutHint: "Ctrl ,"
        onTriggered: sessionMenu.log += "settings;"
      }
      MenuSeparator { objectName: "separator" }
      MenuRow {
        objectName: "save"
        text: "Save"
        enabled: false
      }
      MenuRow {
        objectName: "export"
        glyph: Icons.layers
        text: "Export <i>all</i>"
        detail: "PNG, PDF or CSV"
        onTriggered: sessionMenu.log += "export;"
      }
      MenuRow {
        objectName: "light"
        checkable: true
        checked: true
        text: "Light basemap"
      }
      Menu {
        title: "Open recent"
        MenuRow { text: "hindcast.movs" }
      }
    }
  }
)";

QObject* menu(const QuickHarness& harness) {
  QObject* const found = harness.find_object(QStringLiteral("menu"));
  REQUIRE(found != nullptr);
  return found;
}

bool menu_open(const QuickHarness& harness) {
  return menu(harness)->property("opened").toBool();
}

QString log(const QuickHarness& harness) {
  return menu(harness)->property("log").toString();
}

/// Opens the menu from the keyboard: Tab to its button, Space.
void open_from_keyboard(QuickHarness& harness) {
  tab(harness);
  REQUIRE(item_named(harness, "opener")->hasActiveFocus());
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  REQUIRE(drive_until([&harness] { return menu_open(harness); }, 5s));
}

/// The row named `name`, in the open menu.
QQuickItem* row(const QuickHarness& harness, const char* name) {
  auto* const found =
      menu(harness)->findChild<QQuickItem*>(QString::fromLatin1(name));
  INFO("row " << name);
  REQUIRE(found != nullptr);
  return found;
}

bool highlighted(const QQuickItem& item) {
  return item.property("highlighted").toBool();
}

}  // namespace

TEST_CASE("An open Menu is a popup menu of named rows", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_from_keyboard(harness);
  // The menu has the focus; the rows' icons, details and hints are no
  // nodes of their own.
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Button \"Session\"\n"
        "  PopupMenu \"\" focused\n"
        "    MenuItem \"Settings\"\n"
        "    Separator \"\"\n"
        "    MenuItem \"Save\" disabled\n"
        "    MenuItem \"Export <i>all</i>\"\n"
        "    MenuItem \"Light basemap\" checked\n"
        "    MenuItem \"Open recent\"\n");
}

TEST_CASE("Down and Up highlight the enabled rows, the ring on the reached one",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_from_keyboard(harness);
  QQuickItem* const settings = row(harness, "settings");
  QQuickItem* const exported = row(harness, "export");
  harness.press_key(Qt::Key_Down);
  CHECK(highlighted(*settings));
  CHECK(settings->hasActiveFocus());
  CHECK(focus_ring_shown(*settings));
  // Past the separator and the disabled row.
  harness.press_key(Qt::Key_Down);
  CHECK(highlighted(*exported));
  CHECK(focus_ring_shown(*exported));
  CHECK_FALSE(highlighted(*settings));
  CHECK_FALSE(focus_ring_shown(*settings));
  harness.press_key(Qt::Key_Up);
  CHECK(highlighted(*settings));
}

TEST_CASE(
    "Enter and Space trigger the highlighted row, which closes the menu "
    "and returns the focus",
    "[ui][controls]") {
  struct Key {
    const char* name;
    Qt::Key key;
    Qt::KeyboardModifiers modifiers;
    const char* text;
  };
  for (const Key& key : {Key{.name = "Space",
                             .key = Qt::Key_Space,
                             .modifiers = Qt::NoModifier,
                             .text = " "},
                         Key{.name = "Return",
                             .key = Qt::Key_Return,
                             .modifiers = Qt::NoModifier,
                             .text = "\r"},
                         Key{.name = "Enter",
                             .key = Qt::Key_Enter,
                             .modifiers = Qt::KeypadModifier,
                             .text = "\r"}}) {
    INFO("key " << key.name);
    QuickHarness harness;
    static_cast<void>(load_controls(harness, button_with_menu));
    open_from_keyboard(harness);
    harness.press_key(Qt::Key_Down);
    harness.press_key(Qt::Key_Down);
    harness.press_key(key.key, key.modifiers, QString::fromLatin1(key.text));
    CHECK(log(harness) == QStringLiteral("export;"));
    CHECK(drive_until([&harness] { return not menu_open(harness); }, 5s));
    CHECK(item_named(harness, "opener")->hasActiveFocus());
  }
}

TEST_CASE("Escape closes the Menu and returns the focus to its button",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_from_keyboard(harness);
  harness.press_key(Qt::Key_Down);
  harness.press_key(Qt::Key_Escape);
  CHECK(drive_until([&harness] { return not menu_open(harness); }, 5s));
  CHECK(item_named(harness, "opener")->hasActiveFocus());
  CHECK(log(harness).isEmpty());
}

TEST_CASE("Hovered, a row is highlighted without the ring; a click triggers it",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  harness.click(*item_named(harness, "opener"));
  REQUIRE(drive_until([&harness] { return menu_open(harness); }, 5s));
  QQuickItem* const settings = row(harness, "settings");
  harness.hover(*settings);
  CHECK(highlighted(*settings));
  CHECK_FALSE(focus_ring_shown(*settings));
  harness.click(*settings);
  CHECK(log(harness) == QStringLiteral("settings;"));
  CHECK(drive_until([&harness] { return not menu_open(harness); }, 5s));
}

TEST_CASE("A MenuRow shows its icon, text, detail, hint and chevron",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_from_keyboard(harness);
  const QQuickItem* const settings = row(harness, "settings");
  const QQuickItem* const icon = icon_of(harness, *settings, "settings");
  const QQuickItem* const label =
      text_item(*settings, QStringLiteral("Settings"));
  const QQuickItem* const hint = text_item(*settings, QStringLiteral("Ctrl ,"));
  CHECK(icon->mapToScene({}).x() < label->mapToScene({}).x());
  // The hint sits at the row's right edge.
  CHECK(hint->isVisible());
  CHECK(hint->mapToItem(settings, {hint->width(), 0}).x() ==
        settings->width() - settings->property("rightPadding").toDouble());
  // The detail, under the text.
  const QQuickItem* const exported = row(harness, "export");
  const QQuickItem* const detail =
      text_item(*exported, QStringLiteral("PNG, PDF or CSV"));
  CHECK(detail->isVisible());
  CHECK(detail->mapToScene({}).y() >
        text_item(*exported, QStringLiteral("Export <i>all</i>"))
            ->mapToScene({})
            .y());
  // Rows without an icon keep their text aligned with the others'.
  CHECK(text_item(*row(harness, "save"), QStringLiteral("Save"))
            ->mapToScene({})
            .x() == label->mapToScene({}).x());
  // A checked row shows the check in the icon's place.
  CHECK(icon_of(harness, *row(harness, "light"), "check")->isVisible());
  // The submenu's row: a chevron, no hint.
  const QQuickItem* const submenu_row = container_item(*menu(harness), 5);
  CHECK(submenu_row->property("text").toString() ==
        QStringLiteral("Open recent"));
  CHECK(icon_of(harness, *submenu_row, "chevron_right")->isVisible());
}

TEST_CASE("A Menu is as wide as its widest row and stays in the window",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_from_keyboard(harness);
  QObject* const popup = menu(harness);
  const QQuickItem* const exported = row(harness, "export");
  const double padding = token(harness, "space2").toDouble();
  double widest = 0;
  for (const QQuickItem* const item : container_items(*menu(harness))) {
    widest = std::max(widest, item->implicitWidth());
  }
  CHECK(popup->property("width").toDouble() == widest + 2 * padding);
  CHECK(exported->width() == widest);
  // Drawn as an item of the window, never a native menu or window.
  CHECK(part(*popup, "contentItem")->window() == &harness.window());
}

TEST_CASE("Menu and MenuRow take their colors from Tokens, in both themes",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_from_keyboard(harness);
  harness.press_key(Qt::Key_Down);
  const QQuickItem* const settings = row(harness, "settings");
  const QQuickItem* const exported = row(harness, "export");
  const QQuickItem* const face =
      part(*menu(harness), "background")
          ->findChild<QQuickItem*>(QStringLiteral("face"));
  REQUIRE(face != nullptr);
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*face) == token_color(harness, "surfaceSolid"));
    CHECK(color_of(*part(*settings, "background")) ==
          token_color(harness, "surfaceHover"));
    CHECK(color_of(*part(*exported, "background")).alpha() == 0);
    CHECK(color_of(*text_item(*settings, QStringLiteral("Settings"))) ==
          token_color(harness, "textPrimary"));
    CHECK(color_of(*icon_of(harness, *settings, "settings")) ==
          token_color(harness, "textSecondary"));
    CHECK(color_of(*text_item(*settings, QStringLiteral("Ctrl ,"))) ==
          token_color(harness, "textTertiary"));
    CHECK(color_of(*text_item(*exported, QStringLiteral("PNG, PDF or CSV"))) ==
          token_color(harness, "textTertiary"));
    CHECK(color_of(*icon_of(harness, *row(harness, "light"), "check")) ==
          token_color(harness, "textAccent"));
    CHECK(color_of(*part(*row(harness, "separator"), "contentItem")) ==
          token_color(harness, "divider"));
  }
}

TEST_CASE("The Menu's outline and separators thicken in high contrast",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_from_keyboard(harness);
  const QQuickItem* const line =
      part(*row(harness, "separator"), "contentItem");
  CHECK(line->height() == token(harness, "outlineWidth").toDouble());
  check_outline_thickens(harness,
                         *part(*menu(harness), "background")
                              ->findChild<QQuickItem*>(QStringLiteral("face")));
  CHECK(line->height() == token(harness, "outlineWidth").toDouble());
  CHECK(line->height() > 1.0);
}

TEST_CASE("A disabled MenuRow is dimmed and ignores clicks", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_from_keyboard(harness);
  QQuickItem* const save = row(harness, "save");
  CHECK(save->opacity() == token(harness, "disabledOpacity").toDouble());
  harness.click(*save);
  CHECK(menu_open(harness));
  CHECK(log(harness).isEmpty());
}

TEST_CASE("A MenuRow is a control's height and a large enough target",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_from_keyboard(harness);
  const QQuickItem* const settings = row(harness, "settings");
  CHECK(settings->height() == token(harness, "controlHeight").toDouble());
  check_target_size(*settings);
  // Two lines make a taller row.
  CHECK(row(harness, "export")->height() > settings->height());
}
