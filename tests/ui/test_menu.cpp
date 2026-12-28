// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house Menu, MenuRow and MenuSeparator (src/ui/qml/design/Menu.qml,
// MenuRow.qml, MenuSeparator.qml; docs/gui-design.md §6.4): the checklist
// with the menu opened from a button, the rows' parts, and the colors in
// both themes. Every test opens the menu, so the harness checks the rows'
// text.

#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

// A button that opens a menu: rows with an icon and a shortcut, a
// separator, a disabled row, a row with detail, a checkable row and a
// submenu. The menu logs each row triggered.
const QByteArray button_with_menu = R"(
  Button {
    objectName: "opener"
    text: "Session"
    onClicked: sessionMenu.toggle()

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
        glyph: Icons.map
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
        objectName: "recent"
        title: "Open recent"
        glyph: Icons.history
        hint: "3 files"
        MenuRow { objectName: "hindcast"; text: "hindcast.movs" }
      }
    }
  }
)";

QString log(const QuickHarness& harness) {
  return popup_named(harness, "menu")->property("log").toString();
}

/// Opens the menu from the keyboard, from its button.
void open_menu(QuickHarness& harness) {
  open_from_keyboard(harness, *item_named(harness, "opener"),
                     *popup_named(harness, "menu"));
}

/// The row named `name`, in the open menu.
QQuickItem* row(const QuickHarness& harness, const char* name) {
  auto* const found = popup_named(harness, "menu")
                          ->findChild<QQuickItem*>(QString::fromLatin1(name));
  INFO("row " << name);
  REQUIRE(found != nullptr);
  return found;
}

bool highlighted(const QQuickItem& item) {
  return item.property("highlighted").toBool();
}

/// The menu's last row, the submenu's.
QQuickItem* submenu_row(const QuickHarness& harness) {
  QObject& popup = *popup_named(harness, "menu");
  return container_item(popup, popup.property("count").toInt() - 1);
}

/// The rectangle `popup` covers in the window: its background's.
QRectF scene_rect(const QObject& popup) {
  const QQuickItem* const background = part(popup, "background");
  return background->mapRectToScene(
      QRectF{0.0, 0.0, background->width(), background->height()});
}

}  // namespace

TEST_CASE("An open Menu is a popup menu of named rows", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_menu(harness);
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
  open_menu(harness);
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
  for (const ActivationKey& key : activation_keys) {
    INFO("key " << key.name);
    QuickHarness harness;
    static_cast<void>(load_controls(harness, button_with_menu));
    open_menu(harness);
    harness.press_key(Qt::Key_Down);
    harness.press_key(Qt::Key_Down);
    press(harness, key);
    CHECK(log(harness) == QStringLiteral("export;"));
    CHECK(wait_until_closed(*popup_named(harness, "menu")));
    CHECK(item_named(harness, "opener")->hasActiveFocus());
  }
}

TEST_CASE("Escape closes the Menu and returns the focus to its button",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_menu(harness);
  harness.press_key(Qt::Key_Down);
  harness.press_key(Qt::Key_Escape);
  CHECK(wait_until_closed(*popup_named(harness, "menu")));
  CHECK(item_named(harness, "opener")->hasActiveFocus());
  CHECK(log(harness).isEmpty());
}

TEST_CASE("A second click on its button closes the Menu", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  const QObject* const menu = popup_named(harness, "menu");
  check_clicks_toggle(harness, *item_named(harness, "opener"), *menu);
  // So does a press elsewhere.
  harness.press(
      QPointF{harness.window().width() - 2.0, harness.window().height() - 2.0});
  CHECK(wait_until_closed(*menu));
}

TEST_CASE("Hovered, a row is highlighted without the ring; a click triggers it",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  harness.click(*item_named(harness, "opener"));
  REQUIRE(wait_until_opened(*popup_named(harness, "menu")));
  QQuickItem* const settings = row(harness, "settings");
  harness.hover(*settings);
  CHECK(highlighted(*settings));
  CHECK_FALSE(focus_ring_shown(*settings));
  harness.click(*settings);
  CHECK(log(harness) == QStringLiteral("settings;"));
  CHECK(wait_until_closed(*popup_named(harness, "menu")));
}

TEST_CASE("A MenuRow shows its icon, text, detail, hint and chevron",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_menu(harness);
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
  const QQuickItem* const recent = submenu_row(harness);
  CHECK(recent->property("text").toString() == QStringLiteral("Open recent"));
  CHECK(icon_of(harness, *recent, "chevron_right")->isVisible());
}

TEST_CASE("Screen readers hear a MenuRow's detail and hint as its description",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_menu(harness);
  CHECK(accessible_description(*row(harness, "settings")) ==
        QStringLiteral("Ctrl ,"));
  CHECK(accessible_description(*row(harness, "export")) ==
        QStringLiteral("PNG, PDF or CSV"));
  CHECK(accessible_description(*row(harness, "save")).isEmpty());
}

TEST_CASE(
    "Right opens a submenu beside its row, its first row highlighted; Left "
    "closes it",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_menu(harness);
  // Settings, Export, Light basemap, Open recent.
  for (int i = 0; i < 4; ++i) {
    harness.press_key(Qt::Key_Down);
  }
  QQuickItem* const recent = submenu_row(harness);
  REQUIRE(highlighted(*recent));
  QObject* const submenu = popup_named(harness, "recent");
  harness.press_key(Qt::Key_Right);
  REQUIRE(wait_until_opened(*submenu));
  QQuickItem* const hindcast = row(harness, "hindcast");
  CHECK(highlighted(*hindcast));
  CHECK(hindcast->hasActiveFocus());
  CHECK(focus_ring_shown(*hindcast));
  // Cascading: the menu stays open, the submenu beside it.
  CHECK(is_open(*popup_named(harness, "menu")));
  check_popup_gap(harness, *face_of(*popup_named(harness, "menu")), *submenu);
  harness.press_key(Qt::Key_Left);
  CHECK(wait_until_closed(*submenu));
  CHECK(is_open(*popup_named(harness, "menu")));
  CHECK(highlighted(*recent));
  CHECK(recent->hasActiveFocus());
}

TEST_CASE("A click opens a submenu with no ring on its first row",
          "[ui][controls]") {
  QuickHarness harness;
  // A menu short enough for the window: none of it scrolled away.
  static_cast<void>(load_controls(harness, R"(
  Button {
    objectName: "opener"
    text: "Session"
    onClicked: sessionMenu.toggle()
    Menu {
      id: sessionMenu
      objectName: "menu"
      y: parent.height
      MenuRow { text: "Settings" }
      Menu {
        objectName: "recent"
        title: "Open recent"
        MenuRow { objectName: "hindcast"; text: "hindcast.movs" }
      }
    }
  }
)"));
  open_menu(harness);
  QObject* const submenu = popup_named(harness, "recent");
  harness.click(*submenu_row(harness));
  REQUIRE(wait_until_opened(*submenu));
  QQuickItem* const hindcast = row(harness, "hindcast");
  CHECK(highlighted(*hindcast));
  CHECK_FALSE(focus_ring_shown(*hindcast));
  // A click on the menu's button closes both.
  harness.click(*item_named(harness, "opener"));
  CHECK(wait_until_closed(*submenu));
  CHECK(wait_until_closed(*popup_named(harness, "menu")));
}

TEST_CASE("A Menu is as wide as its widest row", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_menu(harness);
  QObject* const popup = popup_named(harness, "menu");
  const QQuickItem* const exported = row(harness, "export");
  const double padding = token(harness, "space2").toDouble();
  double widest = 0;
  for (const QQuickItem* const item : container_items(*popup)) {
    widest = std::max(widest, item->implicitWidth());
  }
  CHECK(popup->property("width").toDouble() == widest + 2 * padding);
  CHECK(exported->width() == widest);
}

TEST_CASE("A Menu is drawn in the window, never as a native menu",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_menu(harness);
  check_drawn_in_window(harness, *popup_named(harness, "menu"));
}

TEST_CASE("A Menu opens below its button", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  Button {
    objectName: "opener"
    // Clear of the menu's margins.
    x: 40
    y: 20
    text: "Session"
    onClicked: sessionMenu.toggle()
    Menu {
      id: sessionMenu
      objectName: "menu"
      y: parent.height
      MenuRow { text: "Settings" }
    }
  }
)"));
  open_menu(harness);
  const QQuickItem* const opener = item_named(harness, "opener");
  const QRectF placed = scene_rect(*popup_named(harness, "menu"));
  CHECK(placed.top() == opener->mapToScene({0.0, opener->height()}).y());
  CHECK(placed.left() == opener->mapToScene({}).x());
}

TEST_CASE("A Menu taller than the window keeps Tokens.space2 from its edges",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_menu(harness);
  const double margin = token(harness, "space2").toDouble();
  const QRectF placed = scene_rect(*popup_named(harness, "menu"));
  // The six rows do not fit the 200-pixel window.
  REQUIRE(popup_named(harness, "menu")->property("implicitHeight").toDouble() >
          harness.window().height() - 2 * margin);
  CHECK(placed.top() >= margin);
  CHECK(placed.bottom() <= harness.window().height() - margin);
}

TEST_CASE("Menu and MenuRow take their colors from Tokens, in both themes",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_menu(harness);
  harness.press_key(Qt::Key_Down);
  const QQuickItem* const settings = row(harness, "settings");
  const QQuickItem* const exported = row(harness, "export");
  const QQuickItem* const face = face_of(*popup_named(harness, "menu"));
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
  open_menu(harness);
  const QQuickItem* const line =
      part(*row(harness, "separator"), "contentItem");
  const double normal = line->height();
  CHECK(normal == token(harness, "outlineWidth").toDouble());
  const QQuickItem* const face = face_of(*popup_named(harness, "menu"));
  check_outline_thickens(harness, *face);
  CHECK(line->height() == token(harness, "outlineWidth").toDouble());
  CHECK(line->height() > normal);
}

TEST_CASE("A disabled MenuRow is dimmed and ignores clicks", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_menu(harness);
  QQuickItem* const save = row(harness, "save");
  CHECK(save->opacity() == token(harness, "disabledOpacity").toDouble());
  harness.click(*save);
  CHECK(is_open(*popup_named(harness, "menu")));
  CHECK(log(harness).isEmpty());
}

TEST_CASE("A MenuRow is a control's height and a large enough target",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, button_with_menu));
  open_menu(harness);
  const QQuickItem* const settings = row(harness, "settings");
  CHECK(settings->height() == token(harness, "controlHeight").toDouble());
  check_target_size(*settings);
  // Two lines make a taller row.
  CHECK(row(harness, "export")->height() > settings->height());
}
