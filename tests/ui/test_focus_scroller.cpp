// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house FocusScroller (src/ui/qml/design/FocusScroller.qml;
// docs/gui-design.md §6.4): it scrolls to the control that the keyboard brings
// the focus to, its focus ring included, and stays where a press gives it.

#include <QByteArray>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <Qt>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;
using Catch::Approx;

namespace {

// Six buttons of 40 px, 20 px apart, 340 px in all, and one of 200 px.
const QByteArray buttons = R"(
  FocusScroller {
    id: scroller
    objectName: "scroller"
    x: 20 - room
    y: 20 - room
    width: 200 + 2 * room
    height: 100 + 2 * room
    Column {
      objectName: "column"
      spacing: 20
      Repeater {
        model: 6
        Button {
          required property int index
          objectName: "button" + index
          text: "Button " + index
          width: 200
          height: index === 5 ? 200 : 40
        }
      }
    }
  }
)";

QRectF in_window(const QQuickItem& item) {
  return item.mapRectToScene(QRectF{0, 0, item.width(), item.height()});
}

double scrolled(const QQuickItem& scroller) {
  return scroller.property("contentY").toDouble();
}

// Room for the ring too.
bool shows(const QQuickItem& scroller, const QQuickItem& control,
           double ring_width) {
  return in_window(scroller).contains(in_window(control).adjusted(
      -ring_width, -ring_width, ring_width, ring_width));
}

}  // namespace

TEST_CASE("FocusScroller scrolls to the control that the keyboard is on",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, "\n" + buttons));
  const QQuickItem& scroller = *item_named(harness, "scroller");
  const double ring = token(harness, "focusRingWidth").toDouble();
  // The content stands where the layout has it, the room outside.
  CHECK(in_window(*item_named(harness, "column")).topLeft() ==
        QPointF{20.0, 20.0});
  CHECK(item_named(harness, "column")->width() == 200.0);

  for (const char* const name : {"button0", "button1", "button2", "button3"}) {
    INFO(name);
    tab(harness);
    REQUIRE(item_named(harness, name)->hasActiveFocus());
    CHECK(shows(scroller, *item_named(harness, name), ring));
  }
  // No further than it takes: the button before is still there.
  CHECK(shows(scroller, *item_named(harness, "button2"), ring));
  tab(harness);
  // Of one taller than the view, its top.
  tab(harness);
  const QQuickItem& tall = *item_named(harness, "button5");
  REQUIRE(tall.hasActiveFocus());
  CHECK(in_window(tall).top() == Approx(20.0));
  for (int i = 0; i < 5; ++i) {
    backtab(harness);
  }
  REQUIRE(item_named(harness, "button0")->hasActiveFocus());
  CHECK(scrolled(scroller) == 0.0);
}

TEST_CASE("FocusScroller stays where a press gives the focus",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, "\n" + buttons));
  const QQuickItem& scroller = *item_named(harness, "scroller");
  // Its last 20 px are out of view.
  const QQuickItem& cut = *item_named(harness, "button1");
  item_named(harness, "scroller")->setProperty("height", 90.0);
  const QPointF on_it = in_window(cut).topLeft() + QPointF{30.0, 5.0};
  harness.click(on_it);
  CHECK(cut.hasActiveFocus());
  CHECK(scrolled(scroller) == 0.0);
}

TEST_CASE(
    "FocusScroller is nothing to screen readers, and scrolls only what "
    "does not fit",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
    FocusScroller {
      objectName: "scroller"
      width: 200
      height: implicitHeight
      TextLabel { text: "Words" }
    }
  )"));
  QQuickItem& scroller = *item_named(harness, "scroller");
  CHECK_FALSE(scroller.property("interactive").toBool());
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n  StaticText \"Words\"\n");
  scroller.setHeight(scroller.height() - 1.0);
  CHECK(scroller.property("interactive").toBool());
}
