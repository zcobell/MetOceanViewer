// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house CheckBox (src/ui/qml/design/CheckBox.qml; docs/gui-design.md
// §6.4): the checklist, its box and mark in both themes, the partial
// state, and its outline in high contrast.

#include <QObject>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

const QByteArray two_check_boxes = R"(
  CheckBox {
    objectName: "first"
    text: "Observed"
    onClicked: parent.clicks += 1
  }
  CheckBox {
    objectName: "second"
    x: 200
    tristate: true
    checkState: Qt.PartiallyChecked
    Accessible.name: "All series"
  }
)";

int check_state(const QQuickItem& box) {
  return box.property("checkState").toInt();
}

}  // namespace

TEST_CASE("CheckBox is a Templates check box, named, its state exposed",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_check_boxes));
  QQuickItem* const first = item_named(harness, "first");
  CHECK(first->inherits("QQuickCheckBox"));
  REQUIRE(first->setProperty("checked", true));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  CheckBox \"Observed\" checked\n"
        "  CheckBox \"All series\"\n");
}

TEST_CASE(
    "Tab reaches CheckBoxes in reading order, the ring on keyboard "
    "focus",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_check_boxes));
  check_tab_order_and_ring(harness, *item_named(harness, "first"),
                           *item_named(harness, "second"));
}

TEST_CASE("Space, Enter and a click check and uncheck a CheckBox",
          "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, two_check_boxes);
  const QQuickItem* const first = item_named(harness, "first");
  tab(harness);
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  CHECK(check_state(*first) == Qt::Checked);
  harness.press_key(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
  CHECK(check_state(*first) == Qt::Unchecked);
  harness.press_key(Qt::Key_Enter, Qt::KeypadModifier, QStringLiteral("\r"));
  CHECK(check_state(*first) == Qt::Checked);
  harness.click(*first);
  CHECK(check_state(*first) == Qt::Unchecked);
  CHECK(clicks(*root) == 4);
}

TEST_CASE("A CheckBox shows a check mark, a dash or nothing",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_check_boxes));
  QQuickItem* const first = item_named(harness, "first");
  const QQuickItem* const mark =
      text_item(*first, icon_glyph(harness, "check"));
  CHECK_FALSE(mark->isVisible());
  REQUIRE(first->setProperty("checked", true));
  CHECK(mark->isVisible());
  // Partially checked: a dash.
  const QQuickItem* const dash =
      text_item(*item_named(harness, "second"), icon_glyph(harness, "remove"));
  CHECK(dash->isVisible());
}

TEST_CASE("A checked CheckBox fills with the accent, in both themes",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_check_boxes));
  QQuickItem* const first = item_named(harness, "first");
  const QQuickItem* const box = part(*first, "indicator");
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    REQUIRE(first->setProperty("checked", false));
    CHECK(color_of(*box).alpha() == 0);
    REQUIRE(first->setProperty("checked", true));
    CHECK(color_of(*box) == token_color(harness, "accent"));
    CHECK(color_of(*text_item(*first, icon_glyph(harness, "check"))) ==
          token_color(harness, "textOnAccent"));
    CHECK(color_of(*text_item(*first, QStringLiteral("Observed"))) ==
          token_color(harness, "textPrimary"));
  }
}

TEST_CASE("An unchecked CheckBox's outline thickens in high contrast",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_check_boxes));
  QQuickItem* const first = item_named(harness, "first");
  const auto outline = [first] {
    return part(*first, "indicator")
        ->property("border")
        .value<QObject*>()
        ->property("width")
        .toInt();
  };
  CHECK(outline() == 1);
  set_token_input(harness, "highContrast", true);
  CHECK(outline() == 2);
  CHECK(focus_ring_width(*first) == 3);
}

TEST_CASE("A disabled CheckBox is skipped and does not change",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_check_boxes));
  QQuickItem* const first = item_named(harness, "first");
  first->setEnabled(false);
  tab(harness);
  CHECK(item_named(harness, "second")->hasActiveFocus());
  harness.click(*first);
  CHECK(check_state(*first) == Qt::Unchecked);
  CHECK(first->opacity() == token(harness, "disabledOpacity").toDouble());
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  CheckBox \"Observed\" disabled\n"
        "  CheckBox \"All series\" focused\n");
}

TEST_CASE("CheckBox is a large enough target, with or without text",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_check_boxes));
  check_target_size(*item_named(harness, "first"));
  check_target_size(*item_named(harness, "second"));
}
