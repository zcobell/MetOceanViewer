// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house MonthCalendar (src/ui/qml/design/MonthCalendar.qml;
// docs/gui-design.md §6.4): the month shown, the days off after today and
// before the earliest day with their reasons, the range shaded, the tab
// order, the keys that move the highlight and pick, and a click.

#include <QByteArray>
#include <QMetaObject>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "control_checklist.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

/// The day number (days since 1970-01-01) of December `date`, 2026.
int december(unsigned date) {
  using namespace std::chrono;
  return static_cast<int>(
      sys_days{year{2026} / December / day{date}}.time_since_epoch().count());
}

// A calendar on Tuesday, December 22, 2026, its first day the 3rd, the
// 19th to the 22nd shaded; each pick recorded on the root.
const QByteArray calendar_body = R"(
  id: root
  property int pickedDay: -1
  property int picks: 0
  MonthCalendar {
    objectName: "calendar"
    today: %1
    earliestDay: %2
    earliestReason: "PEGELONLINE keeps 31 days"
    rangeStart: %3
    rangeEnd: %4
    onPicked: day => {
      root.pickedDay = day;
      root.picks += 1;
    }
  }
)";

struct Rig {
  Rig() {
    root = load_controls(harness,
                         QString::fromUtf8(calendar_body)
                             .arg(december(22))
                             .arg(december(3))
                             .arg(december(19))
                             .arg(december(22))
                             .toUtf8(),
                         {.width = 400, .height = 400});
  }
  [[nodiscard]] QQuickItem* calendar() const {
    return item_named(harness, "calendar");
  }
  [[nodiscard]] QQuickItem* day(unsigned date) const {
    return item_in(*calendar(),
                   QStringLiteral("day%1").arg(date).toLatin1().constData());
  }
  [[nodiscard]] QString title() const {
    return item_in(*calendar(), "calendarTitle")->property("text").toString();
  }
  [[nodiscard]] QString reason() const {
    return item_in(*calendar(), "calendarReason")->property("text").toString();
  }
  [[nodiscard]] int highlighted() const {
    return calendar()->property("highlightedDay").toInt();
  }
  [[nodiscard]] int picked() const {
    return root->property("pickedDay").toInt();
  }
  [[nodiscard]] int picks() const { return root->property("picks").toInt(); }

  QuickHarness harness;
  QObject* root = nullptr;
};

}  // namespace

TEST_CASE("MonthCalendar shows today's month, Sunday first", "[ui][controls]") {
  const Rig rig;
  CHECK(rig.title() == QStringLiteral("December 2026"));
  // December 1, 2026 is a Tuesday: the third column of the first week.
  const QQuickItem* const first = rig.day(1);
  CHECK(first->x() == 2 * first->width());
  CHECK(first->y() == 0.0);
  CHECK(rig.day(31)->isVisible());
  CHECK(accessible_description(*rig.day(19)).isEmpty());
  CHECK(item_in(*rig.calendar(), "day19")->property("text").toString() ==
        QStringLiteral("19"));
}

TEST_CASE("MonthCalendar's days off: after today, before the earliest",
          "[ui][controls]") {
  Rig rig;
  CHECK(accessible_description(*rig.day(23)) == QStringLiteral("After today"));
  CHECK(accessible_description(*rig.day(2)) ==
        QStringLiteral("PEGELONLINE keeps 31 days"));
  CHECK(accessible_description(*rig.day(3)).isEmpty());
  CHECK(accessible_description(*rig.day(22)).isEmpty());
  // A click on one picks nothing and says why.
  rig.harness.click(*rig.day(24));
  CHECK(rig.picks() == 0);
  CHECK(rig.reason() == QStringLiteral("After today"));
  rig.harness.click(*rig.day(1));
  CHECK(rig.picks() == 0);
  CHECK(rig.reason() == QStringLiteral("PEGELONLINE keeps 31 days"));
  // A day that can be picked is.
  rig.harness.click(*rig.day(19));
  CHECK(rig.picks() == 1);
  CHECK(rig.picked() == december(19));
  // With a later last day, days after today can be too, up to it.
  REQUIRE(item_named(rig.harness, "calendar")
              ->setProperty("latestDay", december(25)));
  CHECK(accessible_description(*rig.day(26)) == QStringLiteral("After today"));
  CHECK(accessible_description(*rig.day(24)).isEmpty());
  rig.harness.click(*rig.day(24));
  CHECK(rig.picks() == 2);
  CHECK(rig.picked() == december(24));
}

TEST_CASE("MonthCalendar: the turning buttons, then the grid, one tab stop",
          "[ui][controls]") {
  Rig rig;
  QQuickItem* const previous_year =
      item_in(*rig.calendar(), "calendarPreviousYear");
  QQuickItem* const previous = item_in(*rig.calendar(), "calendarPrevious");
  QQuickItem* const next = item_in(*rig.calendar(), "calendarNext");
  QQuickItem* const next_year = item_in(*rig.calendar(), "calendarNextYear");
  QQuickItem* const grid = item_in(*rig.calendar(), "calendarGrid");
  check_tab_order_and_ring(rig.harness, *previous_year, *previous);
  tab(rig.harness);
  CHECK(next->hasActiveFocus());
  tab(rig.harness);
  CHECK(next_year->hasActiveFocus());
  tab(rig.harness);
  CHECK(grid->hasActiveFocus());
  tab(rig.harness);
  CHECK_FALSE(grid->hasActiveFocus());
  // The buttons turn the month. The check above has clicked `previous`.
  CHECK(rig.title() == QStringLiteral("November 2026"));
  rig.harness.click(*next);
  rig.harness.click(*next);
  CHECK(rig.title() == QStringLiteral("January 2027"));
  rig.harness.click(*previous_year);
  CHECK(rig.title() == QStringLiteral("January 2026"));
  rig.harness.click(*next_year);
  rig.harness.click(*next_year);
  CHECK(rig.title() == QStringLiteral("January 2028"));
  for (const QQuickItem* const button :
       {previous_year, previous, next, next_year}) {
    check_target_size(*button);
  }
}

TEST_CASE("MonthCalendar's title has room beside its buttons",
          "[ui][controls]") {
  Rig rig;
  const QQuickItem* const next = item_in(*rig.calendar(), "calendarNext");
  for (int month = 0; month < 12; ++month) {
    INFO(rig.title().toStdString());
    CHECK_FALSE(item_in(*rig.calendar(), "calendarTitle")
                    ->property("truncated")
                    .toBool());
    rig.harness.click(*next);
  }
}

TEST_CASE("A button of MonthCalendar held down goes on turning",
          "[ui][controls]") {
  Rig rig;
  const QQuickItem* const previous =
      item_in(*rig.calendar(), "calendarPreviousYear");
  rig.harness.press(*previous);
  CHECK(drive_until(
      [&rig] { return rig.calendar()->property("shownYear").toInt() <= 2023; },
      10s));
  rig.harness.release(*previous);
}

TEST_CASE("The keyboard goes on from the month that the buttons turned to",
          "[ui][controls]") {
  Rig rig;
  QQuickItem* const grid = item_in(*rig.calendar(), "calendarGrid");
  rig.harness.click(*item_in(*rig.calendar(), "calendarPreviousYear"));
  rig.harness.click(*item_in(*rig.calendar(), "calendarPrevious"));
  REQUIRE(rig.title() == QStringLiteral("November 2025"));
  for (int tabs = 0; tabs < 5 and not grid->hasActiveFocus(); ++tabs) {
    tab(rig.harness);
  }
  REQUIRE(grid->hasActiveFocus());
  CHECK(rig.title() == QStringLiteral("November 2025"));
  CHECK(focus_ring_shown(*rig.day(22)));
  // Shift with Page Up and Page Down: a year.
  rig.harness.press_key(Qt::Key_PageDown, Qt::ShiftModifier);
  CHECK(rig.title() == QStringLiteral("November 2026"));
  rig.harness.press_key(Qt::Key_PageUp, Qt::ShiftModifier);
  rig.harness.press_key(Qt::Key_PageUp, Qt::ShiftModifier);
  CHECK(rig.title() == QStringLiteral("November 2024"));
  CHECK(focus_ring_shown(*rig.day(22)));
}

TEST_CASE("MonthCalendar's keys show where they are after a click",
          "[ui][controls]") {
  Rig rig;
  QQuickItem* const grid = item_in(*rig.calendar(), "calendarGrid");
  grid->forceActiveFocus(Qt::PopupFocusReason);
  CHECK_FALSE(focus_ring_shown(*rig.day(22)));
  rig.harness.press_key(Qt::Key_Left);
  CHECK(focus_ring_shown(*rig.day(21)));
}

TEST_CASE("MonthCalendar without a last day has none off after today",
          "[ui][controls]") {
  Rig rig;
  REQUIRE(rig.calendar()->setProperty("latestDay", QVariant{}));
  CHECK(accessible_description(*rig.day(31)).isEmpty());
  rig.harness.click(*rig.day(31));
  CHECK(rig.picked() == december(31));
}

TEST_CASE("MonthCalendar's keys move the highlight and pick",
          "[ui][controls]") {
  Rig rig;
  QQuickItem* const grid = item_in(*rig.calendar(), "calendarGrid");
  for (int tabs = 0; tabs < 5 and not grid->hasActiveFocus(); ++tabs) {
    tab(rig.harness);
  }
  REQUIRE(grid->hasActiveFocus());
  CHECK(rig.highlighted() == december(22));
  // The highlighted day's ring, and its name for screen readers.
  CHECK(focus_ring_shown(*rig.day(22)));
  CHECK(rig.harness.accessibility_tree().contains(
      QStringLiteral("Table \"Tuesday, December 22, 2026\" focused")));
  rig.harness.press_key(Qt::Key_Left);
  CHECK(rig.highlighted() == december(21));
  rig.harness.press_key(Qt::Key_Up);
  CHECK(rig.highlighted() == december(14));
  rig.harness.press_key(Qt::Key_Home);  // Sunday the 13th
  CHECK(rig.highlighted() == december(13));
  rig.harness.press_key(Qt::Key_End);  // Saturday the 19th
  CHECK(rig.highlighted() == december(19));
  rig.harness.press_key(Qt::Key_Return);
  CHECK(rig.picked() == december(19));
  rig.harness.press_key(Qt::Key_Down);
  CHECK(rig.highlighted() == december(26));
  // After today: Space picks nothing, and the reason shows.
  rig.harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  CHECK(rig.picks() == 1);
  CHECK(rig.reason() == QStringLiteral("After today"));
  // A month back, the same date.
  rig.harness.press_key(Qt::Key_PageUp);
  CHECK(rig.title() == QStringLiteral("November 2026"));
  CHECK(rig.highlighted() == december(26) - 30);
  // Before the earliest day: its reason.
  CHECK(rig.reason() == QStringLiteral("PEGELONLINE keeps 31 days"));
  rig.harness.press_key(Qt::Key_PageDown);
  CHECK(rig.title() == QStringLiteral("December 2026"));
}

TEST_CASE("MonthCalendar shades the range and fills its ends",
          "[ui][controls]") {
  Rig rig;
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(rig.harness, "dark", dark);
    CHECK(rig.day(19)->property("isEnd").toBool());
    CHECK(rig.day(20)->property("inRange").toBool());
    CHECK_FALSE(rig.day(20)->property("isEnd").toBool());
    CHECK_FALSE(rig.day(18)->property("inRange").toBool());
    CHECK(color_of(*text_item(*rig.day(19), QStringLiteral("19"))) ==
          token_color(rig.harness, "textOnAccent"));
    CHECK(color_of(*text_item(*rig.day(18), QStringLiteral("18"))) ==
          token_color(rig.harness, "textPrimary"));
    CHECK(color_of(*text_item(*rig.day(23), QStringLiteral("23"))) ==
          token_color(rig.harness, "textTertiary"));
  }
  check_target_size(*rig.day(1));
}

TEST_CASE("MonthCalendar before 1970: the reason, the range, nothing for none",
          "[ui][controls]") {
  // Day numbers before 1970-01-01 are negative: real days, never "none".
  QuickHarness harness;
  const auto calendar = [&harness](const QByteArray& properties) {
    static_cast<void>(load_controls(harness,
                                    "MonthCalendar { objectName: \"calendar\"; "
                                    "today: 20000; " +
                                        properties + " }",
                                    {.width = 400, .height = 400}));
    QQuickItem* const item = item_named(harness, "calendar");
    // December 31, 1969.
    REQUIRE(QMetaObject::invokeMethod(item, "highlight", Q_ARG(int, -1)));
    REQUIRE(item_in(*item, "calendarTitle")->property("text").toString() ==
            QStringLiteral("December 1969"));
    return item;
  };
  SECTION("a day before a limit of day 0 shows why it is off") {
    const QQuickItem* const item =
        calendar("earliestDay: 0; earliestReason: \"NDBC data begin in 1970\"");
    CHECK(item_in(*item, "calendarReason")->property("text").toString() ==
          QStringLiteral("NDBC data begin in 1970"));
    harness.click(*item_in(*item, "day12"));
    CHECK(item_in(*item, "calendarReason")->property("text").toString() ==
          QStringLiteral("NDBC data begin in 1970"));
  }
  SECTION("a range in 1969 is shaded") {
    const QQuickItem* const item =
        calendar("rangeStart: -10; rangeEnd: -5");  // December 22 to 27
    CHECK(item_in(*item, "day22")->property("isEnd").toBool());
    CHECK(item_in(*item, "day25")->property("inRange").toBool());
    CHECK_FALSE(item_in(*item, "day28")->property("inRange").toBool());
  }
  SECTION("no range: no day is an end") {
    const QQuickItem* const item = calendar("");
    CHECK_FALSE(item_in(*item, "day31")->property("isEnd").toBool());
    CHECK_FALSE(item_in(*item, "day31")->property("inRange").toBool());
  }
}
