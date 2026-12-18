// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house Toggle, an on/off switch (src/ui/qml/design/Toggle.qml;
// docs/gui-design.md §6.4): the checklist, its track in both themes, and
// its outline in high contrast.

#include <QObject>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

const QByteArray two_toggles = R"(
  Toggle {
    objectName: "first"
    text: "Wind"
    onClicked: parent.clicks += 1
  }
  Toggle {
    objectName: "second"
    x: 200
    checked: true
    Accessible.name: "Water level"
  }
)";

bool checked(const QQuickItem& toggle) {
  return toggle.property("checked").toBool();
}

}  // namespace

TEST_CASE("Toggle is a switch, named, its state exposed", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_toggles));
  // A toggle without text takes its name from Accessible.name.
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Switch \"Wind\"\n"
        "  Switch \"Water level\" checked\n");
}

TEST_CASE("Tab reaches Toggles in reading order, the ring on keyboard focus",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_toggles));
  check_tab_order_and_ring(harness, *item_named(harness, "first"),
                           *item_named(harness, "second"));
}

TEST_CASE("Space, Enter and a click flip a Toggle", "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, two_toggles);
  const QQuickItem* const first = item_named(harness, "first");
  tab(harness);
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  CHECK(checked(*first));
  harness.press_key(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
  CHECK_FALSE(checked(*first));
  harness.press_key(Qt::Key_Enter, Qt::KeypadModifier, QStringLiteral("\r"));
  CHECK(checked(*first));
  harness.click(*first);
  CHECK_FALSE(checked(*first));
  CHECK(clicks(*root) == 4);
}

TEST_CASE(
    "A Toggle's track takes the accent when on and is outlined when off, in "
    "both themes",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_toggles));
  const QQuickItem* const off =
      part(*item_named(harness, "first"), "indicator");
  const QQuickItem* const on =
      part(*item_named(harness, "second"), "indicator");
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*on) == token_color(harness, "accent"));
    CHECK(color_of(*off) == token_color(harness, "surfaceHover"));
    CHECK(border_of(*off)->property("color") ==
          token_color(harness, "outlineControl"));
  }
}

TEST_CASE("A Toggle's outline thickens in high contrast", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_toggles));
  QQuickItem* const first = item_named(harness, "first");
  check_outline_thickens(harness, *part(*first, "indicator"));
  CHECK(focus_ring_width(*first) == token(harness, "focusRingWidth").toInt());
}

TEST_CASE("A disabled Toggle is skipped and does not flip", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_toggles));
  QQuickItem* const first = item_named(harness, "first");
  check_disabled_is_skipped(harness, *first, *item_named(harness, "second"));
  CHECK_FALSE(checked(*first));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Switch \"Wind\" disabled\n"
        "  Switch \"Water level\" focused checked\n");
}

TEST_CASE("Toggle is a large enough target, with or without text",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_toggles));
  check_target_size(*item_named(harness, "first"));
  const QQuickItem* const bare = item_named(harness, "second");
  check_target_size(*bare);
  // No text: no room is kept for it.
  const double track = token(harness, "switchTrackWidth").toDouble();
  const double padding = token(harness, "space1").toDouble();
  CHECK(bare->width() == track + 2 * padding);
}
