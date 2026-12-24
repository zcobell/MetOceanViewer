// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house FieldButton (src/ui/qml/design/FieldButton.qml;
// docs/gui-design.md §6.4): the checklist, the keys and the click that ask
// for its popup, a field off with its reason (kept in the tab order), the
// busy mark, and its colors in both themes.

#include <QObject>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "control_checklist.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

// Two fields; each request for a popup bumps the root's counter.
const QByteArray two_fields = R"(
  FieldButton {
    objectName: "first"
    width: 220
    label: "Parameter"
    text: "Discharge"
    detail: "00060 · ft³/s"
    onOpenRequested: parent.clicks += 1
  }
  FieldButton {
    objectName: "second"
    x: 240
    width: 150
    label: "Range"
    glyph: Icons.calendar_today
    text: "Last 3 days"
    onOpenRequested: parent.clicks += 1
  }
)";

/// The field's tooltip (a Popup, a QObject child).
QObject* tool_tip_popup(const QQuickItem& field) {
  for (QObject* const child : field.children()) {
    if (child->inherits("QQuickToolTip")) {
      return child;
    }
  }
  FAIL("no tooltip");
  return nullptr;
}

}  // namespace

TEST_CASE("FieldButton is a combo box named by its label and value",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  ComboBox \"Parameter: Discharge\"\n"
        "  ComboBox \"Range: Last 3 days\"\n");
  CHECK(accessible_description(*item_named(harness, "first")) ==
        QStringLiteral("00060 · ft³/s"));
  // With an icon the label is not drawn: the icon stands for it.
  CHECK_FALSE(text_item(*item_named(harness, "second"), QStringLiteral("Range"))
                  ->isVisible());
  CHECK(text_item(*item_named(harness, "first"), QStringLiteral("Parameter"))
            ->isVisible());
}

TEST_CASE(
    "Tab reaches FieldButtons in reading order, the ring on keyboard "
    "focus",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  check_tab_order_and_ring(harness, *item_named(harness, "first"),
                           *item_named(harness, "second"));
}

TEST_CASE(
    "A FieldButton asks for its popup on a click, Space, Enter and "
    "Alt Down",
    "[ui][controls]") {
  QuickHarness harness;
  QObject* const root = load_controls(harness, two_fields);
  QQuickItem* const first = item_named(harness, "first");
  harness.click(*first);
  CHECK(clicks(*root) == 1);
  press_space_and_enter(harness, *root);
  const int before = clicks(*root);
  harness.press_key(Qt::Key_Down, Qt::AltModifier);
  CHECK(clicks(*root) == before + 1);
  // Down alone is not a request.
  harness.press_key(Qt::Key_Down);
  CHECK(clicks(*root) == before + 1);
}

TEST_CASE("A FieldButton off keeps its tab stop and says why",
          "[ui][controls]") {
  QuickHarness harness;
  QObject* const root = load_controls(harness, R"(
  FieldButton {
    objectName: "first"
    width: 220
    label: "Datum"
    text: "MLLW"
    unavailableReason: "Wind takes no datum"
    onOpenRequested: parent.clicks += 1
  }
  FieldButton {
    objectName: "second"
    x: 240
    label: "Range"
    text: "Last 3 days"
  }
)");
  QQuickItem* const first = item_named(harness, "first");
  tab(harness);
  REQUIRE(first->hasActiveFocus());
  CHECK(first->opacity() == token(harness, "disabledOpacity").toDouble());
  CHECK(accessible_description(*first) ==
        QStringLiteral("Wind takes no datum"));
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  harness.click(*first);
  CHECK(clicks(*root) == 0);
  // The reason shows in the tooltip at once.
  const QObject* const tip = tool_tip_popup(*first);
  CHECK(drive_until([tip] { return tip->property("visible").toBool(); }, 5s));
  CHECK(tip->property("text").toString() ==
        QStringLiteral("Wind takes no datum"));
  // Escape closes it.
  harness.press_key(Qt::Key_Escape);
  CHECK(
      drive_until([tip] { return not tip->property("visible").toBool(); }, 5s));
}

TEST_CASE("A FieldButton with a short value gives the whole in its tooltip",
          "[ui][controls]") {
  QuickHarness harness;
  QObject* const root = load_controls(harness, R"(
  FieldButton {
    objectName: "first"
    width: 220
    label: "Range"
    text: "Dec 19"
    fullText: "Dec 19, 2026 10:00 to 11:00 UTC"
    onOpenRequested: parent.clicks += 1
  }
  FieldButton {
    objectName: "second"
    x: 240
    width: 220
    label: "Datum"
    text: "MLLW"
  }
)");
  QQuickItem* const first = item_named(harness, "first");
  CHECK(harness.accessibility_tree().contains(
      QStringLiteral("\"Range: Dec 19, 2026 10:00 to 11:00 UTC\"")));
  const QObject* const tip = tool_tip_popup(*first);
  tab(harness);
  REQUIRE(first->hasActiveFocus());
  CHECK(drive_until([tip] { return tip->property("visible").toBool(); }, 5s));
  CHECK(tip->property("text").toString() ==
        QStringLiteral("Range: Dec 19, 2026 10:00 to 11:00 UTC"));
  // It makes way for the popup.
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  CHECK(clicks(*root) == 1);
  CHECK(
      drive_until([tip] { return not tip->property("visible").toBool(); }, 5s));
  // A value that is whole already needs none.
  tab(harness);
  CHECK_FALSE(
      item_named(harness, "second")->property("toolTipWanted").toBool());
}

TEST_CASE("A busy FieldButton turns a mark for its chevron", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  FieldButton {
    objectName: "field"
    width: 220
    label: "Parameter"
    text: "Loading…"
    busy: true
  }
)"));
  QQuickItem* const field = item_named(harness, "field");
  CHECK(item_in(*field, "busyMark")->isVisible());
  CHECK_FALSE(icon_of(harness, *field, "expand_more")->isVisible());
  REQUIRE(field->setProperty("busy", false));
  CHECK_FALSE(item_in(*field, "busyMark")->isVisible());
  CHECK(icon_of(harness, *field, "expand_more")->isVisible());
}

TEST_CASE("A disabled FieldButton is skipped", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  check_disabled_is_skipped(harness, *item_named(harness, "first"),
                            *item_named(harness, "second"));
}

TEST_CASE("FieldButton is a control's height, its colors from Tokens",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  QQuickItem* const first = item_named(harness, "first");
  CHECK(first->height() == token(harness, "controlHeight").toDouble());
  check_target_size(*first);
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*part(*first, "background")) ==
          token_color(harness, "surfaceSunken"));
    CHECK(color_of(*text_item(*first, QStringLiteral("Discharge"))) ==
          token_color(harness, "textPrimary"));
    CHECK(color_of(*text_item(*first, QStringLiteral("Parameter"))) ==
          token_color(harness, "textSecondary"));
  }
}
