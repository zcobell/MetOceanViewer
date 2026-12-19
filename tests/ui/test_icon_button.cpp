// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house IconButton (src/ui/qml/design/IconButton.qml;
// docs/gui-design.md §6.4): the checklist; its text is its tooltip and its
// name.

#include <QObject>
#include <QPointF>
#include <QQuickItem>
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

const QByteArray two_icon_buttons = R"(
  IconButton {
    objectName: "first"
    glyph: Icons.settings
    text: "Settings"
    onClicked: parent.clicks += 1
  }
  IconButton {
    objectName: "second"
    x: 200
    checkable: true
    glyph: Icons.help
    text: "Help"
  }
)";

/// The tooltip of `button`: its only ToolTip child.
QObject* tool_tip(const QQuickItem& button) {
  const QObjectList& children = button.children();
  const auto is_tool_tip = [](const QObject* child) {
    return child->inherits("QQuickToolTip");
  };
  REQUIRE(std::ranges::count_if(children, is_tool_tip) == 1);
  return *std::ranges::find_if(children, is_tool_tip);
}

bool tool_tip_open(const QQuickItem& button) {
  return tool_tip(button)->property("opened").toBool();
}

}  // namespace

TEST_CASE("IconButton is a button named by its text, its icon hidden",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_icon_buttons));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Button \"Settings\"\n"
        "  Button \"Help\"\n");
}

TEST_CASE("IconButton needs a glyph and a text", "[ui][controls]") {
  SECTION("no text") {
    QuickHarness harness;
    const auto loaded = harness.load_source(
        "import QtQuick\nimport MetOceanViewer.Design\n"
        "Item { IconButton { glyph: Icons.help } }\n");
    REQUIRE_FALSE(loaded.has_value());
    CHECK(loaded.error().contains(QStringLiteral("text")));
  }
  SECTION("no glyph") {
    QuickHarness harness;
    const auto loaded = harness.load_source(
        "import QtQuick\nimport MetOceanViewer.Design\n"
        "Item { IconButton { text: \"Help\" } }\n");
    REQUIRE_FALSE(loaded.has_value());
    CHECK(loaded.error().contains(QStringLiteral("glyph")));
  }
}

TEST_CASE(
    "Tab reaches IconButtons in reading order, the ring on keyboard "
    "focus",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_icon_buttons));
  check_tab_order_and_ring(harness, *item_named(harness, "first"),
                           *item_named(harness, "second"));
}

TEST_CASE("Space and Enter press an IconButton", "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, two_icon_buttons);
  tab(harness);
  REQUIRE(item_named(harness, "first")->hasActiveFocus());
  press_space_and_enter(harness, *root);
}

TEST_CASE("An IconButton shows hover and press over its fill",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_icon_buttons));
  check_state_layer(harness, *item_named(harness, "first"));
}

TEST_CASE("IconButton shows its text as a tooltip on hover", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_icon_buttons));
  const QQuickItem* const first = item_named(harness, "first");
  harness.hover(*first);
  // After Tokens.toolTipDelay.
  REQUIRE(drive_until([first] { return tool_tip_open(*first); }, 5s));
  harness.hover(QPointF{-1.0, -1.0});  // outside the window
  CHECK(drive_until([first] { return not tool_tip_open(*first); }, 5s));
}

TEST_CASE("IconButton shows its text as a tooltip on keyboard focus",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_icon_buttons));
  const QQuickItem* const first = item_named(harness, "first");
  CHECK_FALSE(tool_tip_open(*first));
  tab(harness);
  // After Tokens.toolTipDelay.
  REQUIRE(drive_until([first] { return tool_tip_open(*first); }, 5s));
  CHECK(tool_tip(*first)->property("text").toString() ==
        QStringLiteral("Settings"));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Button \"Settings\" focused\n"
        "  Button \"Help\"\n"
        "  ToolTip \"Settings\"\n");
  // Escape closes it; the button keeps the focus.
  harness.press_key(Qt::Key_Escape);
  CHECK(drive_until([first] { return not tool_tip_open(*first); }, 5s));
  CHECK(first->hasActiveFocus());
}

TEST_CASE("A checked IconButton takes the accent, in both themes",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_icon_buttons));
  QQuickItem* const help = item_named(harness, "second");
  const QQuickItem* const icon = icon_of(harness, *help, "help");
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    REQUIRE(help->setProperty("checked", false));
    CHECK(color_of(*icon) == token_color(harness, "textSecondary"));
    CHECK(color_of(*part(*help, "background")).alpha() == 0);
    harness.click(*help);
    CHECK(help->property("checked").toBool());
    CHECK(color_of(*icon) == token_color(harness, "textAccent"));
    CHECK(color_of(*part(*help, "background")) ==
          token_color(harness, "accentSoft"));
  }
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Button \"Settings\"\n"
        "  Button \"Help\" focused checked\n");
}

TEST_CASE("An IconButton that fills when checked: outline, then filled",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  IconButton {
    objectName: "star"
    checkable: true
    fillsWhenChecked: true
    filledColor: Tokens.warning
    glyph: Icons.star
    text: "Favorite"
  }
)"));
  QQuickItem* const star = item_named(harness, "star");
  const QQuickItem* const icon = icon_of(harness, *star, "star");
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    REQUIRE(star->setProperty("checked", false));
    CHECK_FALSE(icon->property("filled").toBool());
    CHECK(color_of(*icon) == token_color(harness, "textSecondary"));
    harness.click(*star);
    CHECK(star->property("checked").toBool());
    CHECK(icon->property("filled").toBool());
    CHECK(color_of(*icon) == token_color(harness, "warning"));
    // The filled icon says it: no tint behind it.
    CHECK(color_of(*part(*star, "background")).alpha() == 0);
  }
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Button \"Favorite\" focused checked\n");
}

TEST_CASE("A disabled IconButton is skipped and ignores clicks",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_icon_buttons));
  check_disabled_is_skipped(harness, *item_named(harness, "first"),
                            *item_named(harness, "second"));
  // The second's tooltip waits for its delay: not open yet.
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Button \"Settings\" disabled\n"
        "  Button \"Help\" focused\n");
}

TEST_CASE("IconButton is a square control and a large enough target",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_icon_buttons));
  const QQuickItem* const first = item_named(harness, "first");
  CHECK(first->width() == token(harness, "controlHeight").toDouble());
  CHECK(first->height() == first->width());
  check_target_size(*first);
}
