// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house CalendarField (src/ui/qml/design/CalendarField.qml): a DateField
// whose picture is a button that opens a MonthCalendar beside it: the
// checklist of the button, where the calendar opens and at what, a day chosen
// by pointer and by keys, what closes it, and where the focus goes.

#include <QByteArray>
#include <QCursor>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

/// The day number (days since 1970-01-01) of September `date`, 2004.
int september(unsigned date) {
  using namespace std::chrono;
  return static_cast<int>(
      sys_days{year{2004} / September / day{date}}.time_since_epoch().count());
}

// A field on September 5, 2004 (or no day), at %1 from the top; each pick
// recorded on the root; then a plain field. Today is September 20.
const QByteArray fields = R"(
  id: root
  property var day: %2
  property int picks: 0
  CalendarField {
    objectName: "date"
    x: 100
    y: %1
    width: 180
    Accessible.name: "Start"
    text: "Sep 5, 2004"
    onCalendarRequested: toggleCalendar(root.day, %3)
    onPicked: day => {
      root.day = day;
      root.picks += 1;
    }
  }
  DateField {
    objectName: "after"
    x: 420
    y: %1
    width: 160
    Accessible.name: "Time"
  }
)";

struct Rig {
  explicit Rig(int top = 0, bool with_day = true) {
    static_cast<void>(
        load_controls(harness,
                      QString::fromUtf8(fields)
                          .arg(top)
                          .arg(with_day ? QString::number(september(5))
                                        : QStringLiteral("undefined"))
                          .arg(september(20))
                          .toUtf8(),
                      {.width = 600, .height = 400}));
  }
  [[nodiscard]] QQuickItem& field() const {
    return *item_named(harness, "date");
  }
  [[nodiscard]] QQuickItem& after() const {
    return *item_named(harness, "after");
  }
  [[nodiscard]] QQuickItem& button() const {
    return *item_in(field(), "calendarButton");
  }
  [[nodiscard]] QObject& popover() const {
    auto* const found =
        field().findChild<QObject*>(QStringLiteral("calendarPopover"));
    REQUIRE(found != nullptr);
    return *found;
  }
  [[nodiscard]] QQuickItem& calendar() const {
    return *part(popover(), "contentItem");
  }
  void open_by_click() {
    harness.click(button());
    REQUIRE(wait_until_opened(popover()));
  }
  [[nodiscard]] QVariant day() const { return harness.root().property("day"); }
  [[nodiscard]] int picks() const {
    return harness.root().property("picks").toInt();
  }

  QuickHarness harness;
};

}  // namespace

TEST_CASE("CalendarField is a text field with a button", "[ui][controls]") {
  Rig rig;
  CHECK(rig.harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  EditableText \"Start\"\n"
        "    Button \"Open the calendar\"\n"
        "  EditableText \"Time\"\n");
  // Of which field it is.
  CHECK(accessible_description(rig.button()) == QStringLiteral("Start"));
  CHECK(rig.field().height() == token(rig.harness, "controlHeight").toDouble());
  check_target_size(rig.button());
  // The text ends before the button.
  CHECK(rig.field().property("rightPadding").toDouble() >=
        rig.field().width() - rig.button().x());
}

TEST_CASE("Tab goes from a CalendarField's text to its button",
          "[ui][controls]") {
  Rig rig;
  tab(rig.harness);
  CHECK(rig.field().hasActiveFocus());
  tab(rig.harness);
  CHECK(rig.button().hasActiveFocus());
  CHECK(focus_ring_shown(rig.button()));
  tab(rig.harness);
  CHECK(rig.after().hasActiveFocus());
  backtab(rig.harness);
  CHECK(rig.button().hasActiveFocus());
}

TEST_CASE("A CalendarField's button looks like one under the pointer",
          "[ui][controls]") {
  Rig rig;
  check_state_layer(rig.harness, rig.button());
  // The text cursor stops at the button.
  rig.harness.hover(rig.field().mapToScene(QPointF{20, 17}));
  CHECK(rig.harness.window().cursor().shape() == Qt::IBeamCursor);
  rig.harness.hover(rig.button());
  CHECK(rig.harness.window().cursor().shape() == Qt::ArrowCursor);
}

TEST_CASE("A CalendarField's calendar opens at its day, which is marked",
          "[ui][controls]") {
  Rig rig;
  rig.open_by_click();
  check_drawn_in_window(rig.harness, rig.popover());
  CHECK(item_in(rig.calendar(), "calendarTitle")->property("text") ==
        QStringLiteral("September 2004"));
  CHECK(item_in(rig.calendar(), "day5")->property("isEnd").toBool());
  CHECK_FALSE(item_in(rig.calendar(), "day6")->property("isEnd").toBool());
  // The days after today can be chosen too.
  CHECK(accessible_description(*item_in(rig.calendar(), "day30")).isEmpty());
  // One day is a disc, not a range.
  CHECK_FALSE(item_in(rig.calendar(), "day5")->property("inRange").toBool());
}

TEST_CASE("Without a day, a CalendarField's calendar opens at today",
          "[ui][controls]") {
  Rig rig{0, false};
  rig.open_by_click();
  CHECK(rig.calendar().property("highlightedDay").toInt() == september(20));
  CHECK_FALSE(item_in(rig.calendar(), "day20")->property("isEnd").toBool());
  CHECK(rig.picks() == 0);
}

TEST_CASE("A CalendarField's calendar opens again at its day",
          "[ui][controls]") {
  Rig rig;
  rig.open_by_click();
  rig.harness.click(*item_in(rig.calendar(), "calendarPreviousYear"));
  rig.harness.press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(rig.popover()));
  rig.open_by_click();
  CHECK(item_in(rig.calendar(), "calendarTitle")->property("text") ==
        QStringLiteral("September 2004"));
}

TEST_CASE("A day chosen in a CalendarField closes its calendar",
          "[ui][controls]") {
  Rig rig;
  SECTION("by pointer: the button has the focus, without a ring") {
    rig.open_by_click();
    rig.harness.click(*item_in(rig.calendar(), "day14"));
    REQUIRE(wait_until_closed(rig.popover()));
    CHECK(rig.day() == QVariant{september(14)});
    CHECK(rig.button().hasActiveFocus());
    CHECK_FALSE(focus_ring_shown(rig.button()));
  }
  SECTION("by keys: with it") {
    open_from_keyboard(rig.harness, rig.button(), rig.popover());
    CHECK(focus_ring_shown(*item_in(rig.calendar(), "day5")));
    rig.harness.press_key(Qt::Key_Down);
    rig.harness.press_key(Qt::Key_Return);
    REQUIRE(wait_until_closed(rig.popover()));
    CHECK(rig.day() == QVariant{september(12)});
    CHECK(rig.button().hasActiveFocus());
    CHECK(focus_ring_shown(rig.button()));
  }
  CHECK(rig.picks() == 1);
}

TEST_CASE("What closes a CalendarField's calendar without a choice",
          "[ui][controls]") {
  Rig rig;
  SECTION("its button") {
    check_clicks_toggle(rig.harness, rig.button(), rig.popover());
  }
  SECTION("Escape") {
    open_from_keyboard(rig.harness, rig.button(), rig.popover());
    rig.harness.press_key(Qt::Key_Escape);
    REQUIRE(wait_until_closed(rig.popover()));
    CHECK(rig.button().hasActiveFocus());
  }
  SECTION("a press on the empty page") {
    rig.open_by_click();
    rig.harness.click(QPointF{590, 390});
    REQUIRE(wait_until_closed(rig.popover()));
    CHECK(rig.button().hasActiveFocus());
  }
  SECTION("a press on another field, which keeps the focus") {
    // It takes a while to go, as for the user.
    rig.harness.set_motion(true);
    rig.open_by_click();
    rig.harness.click(rig.after());
    CHECK(rig.after().hasActiveFocus());
    REQUIRE(wait_until_closed(rig.popover()));
    CHECK(rig.after().hasActiveFocus());
  }
  SECTION("a press in its own text, which keeps it too") {
    rig.harness.set_motion(true);
    rig.open_by_click();
    rig.harness.click(rig.field().mapToScene(QPointF{20, 17}));
    REQUIRE(wait_until_closed(rig.popover()));
    CHECK(rig.field().hasActiveFocus());
  }
  CHECK(rig.picks() == 0);
}

TEST_CASE("A CalendarField's calendar stands under it, or over it",
          "[ui][controls]") {
  SECTION("under it where there is room") {
    Rig rig{0};
    rig.open_by_click();
    check_popup_gap(rig.harness, rig.field(), rig.popover());
    check_in_window(rig.harness, rig.popover());
    CHECK(face_of(rig.popover())->mapToScene(QPointF{}).y() >
          rig.field().mapToScene(QPointF{}).y());
  }
  SECTION("else over it") {
    Rig rig{360};
    rig.open_by_click();
    check_popup_gap(rig.harness, rig.field(), rig.popover());
    check_in_window(rig.harness, rig.popover());
    CHECK(face_of(rig.popover())->mapToScene(QPointF{}).y() <
          rig.field().mapToScene(QPointF{}).y());
  }
}
