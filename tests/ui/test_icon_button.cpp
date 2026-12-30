// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house IconButton (src/ui/qml/design/IconButton.qml;
// docs/gui-design.md §6.4): the checklist; its text is its tooltip and its
// name.

#include <QColor>
#include <QImage>
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdlib>

#include "control_checklist.hpp"
#include "held_key.hpp"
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

TEST_CASE("A key held down presses an IconButton once", "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, two_icon_buttons);
  tab(harness);
  REQUIRE(item_named(harness, "first")->hasActiveFocus());
  check_held_keys_press_once(harness, *root);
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

namespace {

/// Whether `pixel` is (nearly) `background`.
bool is_background(QColor pixel, QColor background) {
  constexpr int tolerance = 24;
  return std::abs(pixel.red() - background.red()) < tolerance and
         std::abs(pixel.green() - background.green()) < tolerance and
         std::abs(pixel.blue() - background.blue()) < tolerance;
}

/// The background pixels in a disc of radius `radius` at the centre of
/// what `icon` draws (the bounding box of its non-background pixels).
int background_at_centre(const QImage& frame, const QQuickItem& icon,
                         QColor background, int radius) {
  const qreal ratio = frame.devicePixelRatio();
  const QRect area =
      icon.mapRectToScene(QRectF{0, 0, icon.width(), icon.height()})
          .toAlignedRect();
  const QRect pixels{QPoint{static_cast<int>(area.left() * ratio),
                            static_cast<int>(area.top() * ratio)},
                     QSize{static_cast<int>(area.width() * ratio),
                           static_cast<int>(area.height() * ratio)}};
  QRect drawn;
  for (int y = pixels.top(); y <= pixels.bottom(); ++y) {
    for (int x = pixels.left(); x <= pixels.right(); ++x) {
      if (not is_background(frame.pixelColor(x, y), background)) {
        drawn |= QRect{x, y, 1, 1};
      }
    }
  }
  REQUIRE(not drawn.isEmpty());
  const QPoint centre = drawn.center();
  int count = 0;
  for (int dy = -radius; dy <= radius; ++dy) {
    for (int dx = -radius; dx <= radius; ++dx) {
      if (dx * dx + dy * dy <= radius * radius and
          is_background(frame.pixelColor(centre + QPoint{dx, dy}),
                        background)) {
        ++count;
      }
    }
  }
  return count;
}

}  // namespace

// G11's filled star showed the outline at FILL 1: Qt applies the axis to
// the outlines but not the font's GSUB substitution of the solid glyph.
// Icon now shows the filled glyph's own codepoint (Icons.filledGlyphs).
TEST_CASE("A filled icon is solid, an outline icon hollow",
          "[ui][controls][regression]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  Rectangle {
    anchors.fill: parent
    color: Tokens.surfaceSolid
  }
  Icon {
    objectName: "filledStar"
    x: 40
    y: 40
    size: 48
    glyph: Icons.star
    filled: true
    color: Tokens.warning
  }
  Icon {
    objectName: "outlineStar"
    x: 200
    y: 40
    size: 48
    glyph: Icons.star
    color: Tokens.warning
  }
)"));
  const QQuickItem* const filled = item_named(harness, "filledStar");
  const QQuickItem* const outline = item_named(harness, "outlineStar");
  CHECK(filled->property("text").toString() !=
        outline->property("text").toString());
  const QColor background = token_color(harness, "surfaceSolid");
  QImage frame;
  REQUIRE(drive_until(
      [&] {
        frame = harness.window().grabWindow();
        // Drawn: the background in the corner.
        return not frame.isNull() and
               is_background(frame.pixelColor(QPoint{2, 2}), background);
      },
      5s));
  constexpr int radius = 3;
  CHECK(background_at_centre(frame, *filled, background, radius) == 0);
  CHECK(background_at_centre(frame, *outline, background, radius) > 0);
}

TEST_CASE("IconButton's badge shows its count at the icon, and nothing at 0",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_icon_buttons));
  QQuickItem* const button = item_named(harness, "first");
  const QQuickItem* const badge = item_in(*button, "badge");
  CHECK_FALSE(badge->isVisible());
  REQUIRE(button->setProperty("badge", 3));
  CHECK(badge->isVisible());
  const QRectF place = badge->mapRectToItem(
      button, QRectF{0, 0, badge->width(), badge->height()});
  // At the top right of the glyph, inside the button.
  CHECK(place.left() >= button->width() / 2);
  CHECK(place.right() <= button->width());
  CHECK(place.top() >= 0);
  CHECK(place.center().y() < button->height() / 2);
  // The button says what it counts; the number is no node.
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Button \"Settings\"\n"
        "  Button \"Help\"\n");
}

TEST_CASE("An IconButton that is off for a reason says it and does nothing",
          "[ui][controls]") {
  QuickHarness harness;
  QObject* const root = load_controls(harness, R"(
  property string note: "Data are on their way"
  IconButton {
    objectName: "first"
    glyph: Icons.refresh
    text: "Refresh"
    unavailableReason: parent.note
    onRequested: parent.clicks += 1
  }
)");
  QQuickItem* const first = item_named(harness, "first");
  tab(harness);
  // It keeps its tab stop, so its own press does not cost the focus.
  REQUIRE(first->hasActiveFocus());
  CHECK(first->opacity() == token(harness, "disabledOpacity").toDouble());
  CHECK(first->property("text").toString() == QStringLiteral("Refresh"));
  CHECK(accessible_description(*first) ==
        QStringLiteral("Data are on their way"));
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  harness.click(*first);
  CHECK(clicks(*root) == 0);
  CHECK(drive_until([first] { return tool_tip_open(*first); }, 5s));
  CHECK(tool_tip(*first)->property("text").toString() ==
        QStringLiteral("Data are on their way"));

  REQUIRE(root->setProperty("note", QString{}));
  CHECK(first->hasActiveFocus());
  CHECK(first->opacity() == 1.0);
  CHECK(accessible_description(*first).isEmpty());
  press_space_and_enter(harness, *root);
  // The tooltip is gone: what it says may change with the press.
  CHECK(drive_until([first] { return not tool_tip_open(*first); }, 5s));
}
