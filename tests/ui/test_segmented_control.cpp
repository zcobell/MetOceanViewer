// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house SegmentedControl (src/ui/qml/design/SegmentedControl.qml;
// docs/gui-design.md §6.4): the checklist for a composite, one tab stop
// with arrows inside it, and the ChoiceBar mechanics it shares with Rail:
// the user's choices are `activated`, and a binding on currentIndex
// survives them. Rail's test covers a disabled member and the order of
// focus and choice, which a segment, made by the control, cannot show.

#include <QList>
#include <QObject>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

// Three options, the first chosen, counting the user's choices on the root,
// then a button.
const QByteArray units_then_button = R"(
  property int lastActivated: -1
  SegmentedControl {
    objectName: "units"
    width: 240
    Accessible.name: "Units"
    model: ["Metric", "English", "Nautical"]
    onActivated: index => {
      parent.clicks += 1;
      parent.lastActivated = index;
    }
  }
  Button {
    objectName: "after"
    x: 260
    text: "Apply"
  }
)";

QObject* units(const QuickHarness& harness) {
  return item_named(harness, "units");
}

QList<QQuickItem*> segments(const QuickHarness& harness) {
  QList<QQuickItem*> found = container_items(*units(harness));
  REQUIRE(found.size() == 3);
  return found;
}

int current_index(const QuickHarness& harness) {
  return units(harness)->property("currentIndex").toInt();
}

}  // namespace

TEST_CASE("SegmentedControl is a named group of radio buttons",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, units_then_button));
  // The segments' labels are no nodes of their own.
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Grouping \"Units\"\n"
        "    RadioButton \"Metric\" checked\n"
        "    RadioButton \"English\"\n"
        "    RadioButton \"Nautical\"\n"
        "  Button \"Apply\"\n");
}

TEST_CASE("SegmentedControl is one tab stop; Right and Left move within it",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, units_then_button));
  check_one_tab_stop_with_arrows(harness, *units(harness), segments(harness),
                                 *item_named(harness, "after"), Qt::Key_Right,
                                 Qt::Key_Left);
}

TEST_CASE("SegmentedControl's Down and Up move as Right and Left do",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, units_then_button));
  check_one_tab_stop_with_arrows(harness, *units(harness), segments(harness),
                                 *item_named(harness, "after"), Qt::Key_Down,
                                 Qt::Key_Up);
}

TEST_CASE("In a right-to-left layout, Left moves forward", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  LayoutMirroring.enabled: true
  LayoutMirroring.childrenInherit: true
)" + units_then_button));
  check_one_tab_stop_with_arrows(harness, *units(harness), segments(harness),
                                 *item_named(harness, "after"), Qt::Key_Left,
                                 Qt::Key_Right);
}

TEST_CASE("SegmentedControl shows labels that change in the same segments",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, units_then_button));
  QObject& control = *units(harness);
  REQUIRE(control.setProperty("currentIndex", 1));
  const QList<QQuickItem*> before = segments(harness);
  REQUIRE(control.setProperty(
      "model", QStringList{QStringLiteral("SI"), QStringLiteral("US"),
                           QStringLiteral("Nautical miles")}));
  CHECK(harness.accessibility_tree().toStdString().contains(
      "    RadioButton \"SI\"\n"
      "    RadioButton \"US\" checked\n"
      "    RadioButton \"Nautical miles\"\n"));
  const auto& track = *qobject_cast<QQuickItem*>(&control);
  for (const QQuickItem* const segment : segments(harness)) {
    CAPTURE(segment->property("text").toString().toStdString());
    CHECK(segment->isVisible());
    CHECK(segment->width() > 0.0);
    const QRectF place = segment->mapRectToItem(
        &track, QRectF{0.0, 0.0, segment->width(), segment->height()});
    CHECK(QRectF{0.0, 0.0, track.width(), track.height()}.contains(place));
  }
  CHECK(segments(harness) == before);
}

TEST_CASE("Space, Enter and a click choose a segment, activated",
          "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, units_then_button);
  tab(harness);
  press_space_and_enter(harness, *root);
  CHECK(root->property("lastActivated").toInt() == 0);
  harness.click(*segments(harness)[2]);
  CHECK(clicks(*root) == 4);
  CHECK(root->property("lastActivated").toInt() == 2);
  CHECK(current_index(harness) == 2);
  // From the mouse: focus, no ring.
  CHECK(segments(harness)[2]->hasActiveFocus());
  CHECK_FALSE(focus_ring_shown(*segments(harness)[2]));
  harness.press_key(Qt::Key_Left);
  CHECK(clicks(*root) == 5);
  CHECK(root->property("lastActivated").toInt() == 1);
}

TEST_CASE("Setting currentIndex is no user choice: nothing is activated",
          "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, units_then_button);
  REQUIRE(units(harness)->setProperty("currentIndex", 2));
  CHECK(segments(harness)[2]->property("checked").toBool());
  CHECK(clicks(*root) == 0);
}

TEST_CASE("A binding on currentIndex survives the user's choice",
          "[ui][controls]") {
  QuickHarness harness;
  QObject* const root = load_controls(harness, R"(
  property int chosen: 1
  SegmentedControl {
    objectName: "units"
    Accessible.name: "Units"
    model: ["Metric", "English", "Nautical"]
    currentIndex: parent.chosen
  }
  Button {
    objectName: "after"
    x: 260
    text: "Apply"
  }
)");
  CHECK(current_index(harness) == 1);
  harness.click(*segments(harness)[0]);
  CHECK(current_index(harness) == 0);
  // The model changes later, the focus on the old choice: the control
  // follows the model still.
  const MessageCapture messages;
  REQUIRE(root->setProperty("chosen", 2));
  CHECK(current_index(harness) == 2);
  CHECK(segments(harness)[2]->property("checked").toBool());
  // The focus follows the choice, and the tab stop with it; Qt was never
  // asked to drop the tab stop of the item with the focus.
  CHECK(segments(harness)[2]->hasActiveFocus());
  CHECK_FALSE(messages.any_contains("activeFocusOnTab"));
  tab(harness);
  CHECK(item_named(harness, "after")->hasActiveFocus());
  backtab(harness);
  CHECK(segments(harness)[2]->hasActiveFocus());
}

TEST_CASE("A segment shows hover and press in its label's color",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, units_then_button));
  check_state_layer(harness, *segments(harness)[1]);
}

TEST_CASE(
    "The chosen segment is raised and outlined, the others flat, in both "
    "themes",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, units_then_button));
  const QList<QQuickItem*> all = segments(harness);
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*part(*units(harness), "background")) ==
          token_color(harness, "surfaceSunken"));
    const QQuickItem* const chosen = part(*all[0], "background");
    CHECK(color_of(*chosen) == token_color(harness, "surfaceSelected"));
    CHECK(border_of(*chosen)->property("color") ==
          token_color(harness, "outlineControl"));
    CHECK(color_of(*text_item(*all[0], QStringLiteral("Metric"))) ==
          token_color(harness, "textPrimary"));
    CHECK(color_of(*part(*all[1], "background")).alpha() == 0);
    CHECK(color_of(*text_item(*all[1], QStringLiteral("English"))) ==
          token_color(harness, "textSecondary"));
  }
}

TEST_CASE("The chosen segment's outline thickens in high contrast",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, units_then_button));
  check_outline_thickens(harness, *part(*segments(harness)[0], "background"));
}

TEST_CASE("A disabled SegmentedControl is skipped and ignores clicks",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, units_then_button));
  check_disabled_is_skipped(harness, *item_named(harness, "units"),
                            *item_named(harness, "after"));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Grouping \"Units\" disabled\n"
        "    RadioButton \"Metric\" checked disabled\n"
        "    RadioButton \"English\" disabled\n"
        "    RadioButton \"Nautical\" disabled\n"
        "  Button \"Apply\" focused\n");
}

TEST_CASE("SegmentedControl is a control's height; segments share its width",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, units_then_button));
  const QQuickItem* const group = item_named(harness, "units");
  CHECK(group->height() == token(harness, "controlHeight").toDouble());
  const double padding = token(harness, "space1").toDouble();
  const QList<QQuickItem*> all = segments(harness);
  for (const QQuickItem* const segment : all) {
    CHECK(segment->width() == (group->width() - 2 * padding) / 3);
    check_target_size(*segment);
  }
  CHECK(all[0]->mapToScene({}).x() < all[1]->mapToScene({}).x());
  CHECK(all[1]->mapToScene({}).x() < all[2]->mapToScene({}).x());
}

TEST_CASE("SegmentedControl at its own width elides no label",
          "[ui][controls]") {
  // Labels of unequal length, the short one chosen: the long one's equal
  // share still holds it, in either weight.
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  SegmentedControl {
    objectName: "units"
    Accessible.name: "Units"
    model: ["Metric", "English", "Nautical miles"]
  }
)"));
  QQuickItem* const group = item_named(harness, "units");
  const auto none_elided = [&group] {
    for (const QQuickItem* const segment : container_items(*group)) {
      const auto* const label =
          segment->property("contentItem").value<QQuickItem*>();
      REQUIRE(label != nullptr);
      INFO(label->property("text").toString().toStdString());
      CHECK_FALSE(label->property("truncated").toBool());
    }
  };
  none_elided();
  group->setProperty("currentIndex", 2);
  none_elided();
}
