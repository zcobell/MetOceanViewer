// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Details panel's chart under the hand (src/ui/qml/chart/;
// docs/chart-design.md §7.1, §7.5): the crosshair and its readout card, the
// gestures, the keys and what they announce, the zoom pill and the line at now.
// Where its pixels are: test_chart_view_pixels.cpp (label gui).

#include <QColor>
#include <QList>
#include <QPointF>
#include <QPointingDevice>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

#include "chart_view_rig.hpp"
#include "control_checklist.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/test/design.hpp"
#include "mov/test/must.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/compare_slot.hpp"

namespace app = mov::app;
namespace chart = mov::test::chart;
namespace core = mov::core;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using mov::test::Announcements;
using mov::test::chart_view::ChartViewRig;
using mov::test::chart_view::whole_gauge;
using namespace std::chrono_literals;

namespace {

constexpr double day_ms = 86'400'000.0;

[[nodiscard]] QString text_of(const QQuickItem& item) {
  return item.property("text").toString();
}

/// The time at a share of the plot's width, in milliseconds.
[[nodiscard]] double time_at(ChartViewRig& rig, double across) {
  const app::ChartWindow window = rig.surface().window();
  return window.start_ms + (across * (window.end_ms - window.start_ms));
}

[[nodiscard]] double length_ms(ChartViewRig& rig) {
  const app::ChartWindow window = rig.surface().window();
  return window.end_ms - window.start_ms;
}

/// The point of pane `row` at a share of its width and height, in the window.
[[nodiscard]] QPointF at(ChartViewRig& rig, double across, double down = 0.5,
                         int row = 0) {
  const QRectF plot = rig.plot(row);
  return rig.view().mapToScene(QPointF{plot.left() + (across * plot.width()),
                                       plot.top() + (down * plot.height())});
}

void hover(ChartViewRig& rig, double across, double down = 0.5, int row = 0) {
  rig.harness().hover(at(rig, across, down, row));
  rig.settle();
}

void press_key(ChartViewRig& rig, Qt::Key key,
               Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
  rig.harness().press_key(key, modifiers);
  rig.settle();
}

/// The view has the focus from the keyboard.
void focus_view(ChartViewRig& rig) {
  REQUIRE(rig.harness().show());
  mov::test::tab(rig.harness());
  REQUIRE(rig.view().hasActiveFocus());
}

/// Turns the window's loop and the surface until the window has stopped
/// moving by itself.
void run_out(ChartViewRig& rig) {
  QObject* const motion = rig.harness().find_object("chartMotion");
  REQUIRE(motion != nullptr);
  REQUIRE(mov::test::drive_until(
      [&] {
        static_cast<void>(rig.turn());
        return not motion->property("moving").toBool();
      },
      5s));
  rig.settle();
}

/// Label and value of each row the card shows.
[[nodiscard]] QStringList card_rows(ChartViewRig& rig) {
  QStringList out;
  for (QQuickItem* const row : rig.all("readoutRow")) {
    QStringList cells;
    for (const char* const cell : {"readoutLabel", "readoutValue"}) {
      for (const QQuickItem* const item : ChartViewRig::all(*row, cell)) {
        cells << text_of(*item);
      }
    }
    out << cells.join(QStringLiteral(": "));
  }
  return out;
}

[[nodiscard]] QQuickItem& only(ChartViewRig& rig, const char* name) {
  const auto found = rig.all(name);
  INFO(name);
  REQUIRE(found.size() == 1);
  return *found.front();
}

[[nodiscard]] std::unique_ptr<QPointingDevice> test_touchpad() {
  return std::make_unique<QPointingDevice>(
      QStringLiteral("test touchpad"), 1, QInputDevice::DeviceType::TouchPad,
      QPointingDevice::PointerType::Finger, QInputDevice::Capability::Position,
      5, 0);
}

/// The gauge's three days asked for with `after` more to come, now at the end
/// of the observations.
[[nodiscard]] app::ChartContent into_the_future(std::chrono::hours after) {
  return chart::content_from(chart::gauge_specs(),
                             chart::range(chart::t0, chart::t0 + 72h + after));
}

}  // namespace

// ---- Crosshair and card ----

TEST_CASE("A hover puts the crosshair through every pane, with the readout",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  CHECK(rig.all("crosshairLine").isEmpty());
  CHECK(rig.all("readoutCard").isEmpty());

  hover(rig, 0.25);
  const auto lines = rig.all("crosshairLine");
  REQUIRE(lines.size() == 2);
  for (const int row : {0, 1}) {
    const QRectF line = rig.place(*lines[row]);
    const QRectF plot = rig.plot(row);
    CHECK_THAT(line.center().x(),
               WithinAbs(plot.left() + (0.25 * plot.width()), 1.0));
    CHECK(line.width() == 1.0);
    CHECK(line.top() == plot.top());
    CHECK(line.bottom() == plot.bottom());
  }
  // A dot at each value, in its pane.
  CHECK(ChartViewRig::all(rig.pane(0), "crosshairDot").size() == 2);
  CHECK(ChartViewRig::all(rig.pane(1), "crosshairDot").size() == 1);

  // 18 hours in: the 180th sample.
  CHECK(text_of(only(rig, "readoutTime")) ==
        QStringLiteral("Dec 19, 18:00 CST"));
  CHECK(card_rows(rig) == QStringList{QStringLiteral("Observed: 0.270 m"),
                                      QStringLiteral("Predicted: 0.176 m"),
                                      QStringLiteral("Residual: 0.094 m")});

  // The second pane is as good a place, and between the two it stays.
  hover(rig, 0.5, 0.5, 1);
  CHECK(text_of(only(rig, "readoutTime")) ==
        QStringLiteral("Dec 20, 12:00 CST"));
  hover(rig, 0.5, -0.1, 1);
  CHECK(rig.surface().cursor().shown);

  // Left of the plots there is none.
  rig.harness().hover(rig.view().mapToScene(QPointF{2.0, 60.0}));
  rig.settle();
  CHECK_FALSE(rig.surface().cursor().shown);
  CHECK(rig.all("crosshairLine").isEmpty());
  CHECK(rig.all("readoutCard").isEmpty());
}

TEST_CASE("A hover never draws the lines again", "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  static_cast<void>(rig.surface().take_costs());
  for (int i = 1; i < 20; ++i) {
    rig.harness().hover(at(rig, 0.05 * i));
    CHECK(rig.turn() == 0);
  }
  CHECK(rig.surface().cursor().shown);
}

TEST_CASE("The readout card stands beside the crosshair, inside the plot",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  const QRectF plot = rig.plot(0);
  bool left = false;
  bool right = false;
  for (int i = 0; i <= 50; ++i) {
    const double across = 0.01 + (0.0196 * i);
    hover(rig, across);
    const double cross = plot.left() + (across * plot.width());
    const QRectF card = rig.place(only(rig, "readoutCard"));
    CAPTURE(cross, card.left(), card.right());
    CHECK(card.left() >= plot.left());
    CHECK(card.right() <= plot.right());
    CHECK(card.top() >= plot.top());
    CHECK(card.bottom() <= plot.bottom());
    if (card.left() > cross) {
      right = true;
      CHECK_FALSE(left);  // it flips once
      CHECK_THAT(card.left() - cross, WithinAbs(12.0, 1.0));
    } else {
      left = true;
      CHECK_THAT(cross - card.right(), WithinAbs(12.0, 1.0));
    }
  }
  CHECK(left);
  CHECK(right);
}

TEST_CASE("The card says Missing where the line is broken",
          "[ui][chart_view]") {
  auto specs = chart::gauge_specs();
  specs[0].sample = [](std::size_t i) {
    return i > 300 and i < 420 ? core::Sample{core::Missing{}}
                               : core::finite_or_missing(0.5);
  };
  ChartViewRig rig{chart::content_from(specs)};
  hover(rig, 0.5);
  const auto values = rig.all("readoutValue");
  REQUIRE(values.size() == 2);
  CHECK(text_of(*values[0]) == QStringLiteral("Missing"));
  CHECK(values[0]->property("color").value<QColor>() ==
        mov::test::token_color(rig.harness(), "textSecondary"));
  CHECK(values[1]->property("color").value<QColor>() ==
        mov::test::token_color(rig.harness(), "textPrimary"));
  CHECK(rig.all("crosshairDot").size() == 1);
}

TEST_CASE("More than three series: keys and values, in two columns",
          "[ui][chart_view]") {
  std::vector<app::ChartSeries> series;
  for (std::size_t slot = 0; slot < 4; ++slot) {
    auto one =
        chart::chart_series(chart::gauge_specs()[0], chart::station("8729840"));
    one.color = mov::test::must(mov::view::CompareSlot::make(slot));
    series.push_back(std::move(one));
  }
  ChartViewRig rig{chart::content_of(std::move(series))};
  hover(rig, 0.25);
  CHECK(rig.all("readoutLabel").isEmpty());
  CHECK(rig.all("letterDisc").size() == 4);
  const auto rows = rig.all("readoutRow");
  REQUIRE(rows.size() == 4);
  CHECK(rig.place(*rows[0]).top() == rig.place(*rows[1]).top());
  CHECK(rig.place(*rows[0]).right() < rig.place(*rows[1]).left());
  CHECK(rig.place(*rows[2]).top() > rig.place(*rows[0]).bottom());
  // Three of them have their labels, and the letter still.
  rig.chart().setVisible(3, false);
  rig.settle();
  CHECK(rig.all("readoutLabel").size() == 3);
  CHECK(rig.all("letterDisc").size() == 3);
}

// ---- Gestures ----

TEST_CASE("A drag pans, and the data stays under the pointer",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  rig.chart().zoomAt(0.5, 1.0 / 3.0);  // a day, from Dec 20 on
  rig.settle();
  const double start = rig.surface().window().start_ms;
  const double width = rig.plot(0).width();

  hover(rig, 0.5);
  const QPointF from = at(rig, 0.5);
  rig.harness().press(from);
  for (int px = 4; px <= 100; px += 4) {
    rig.harness().drag_to(from + QPointF{static_cast<double>(px), 0.0});
    rig.settle();
  }
  // To the right: to earlier times, by the way of the hand.
  const double moved = (start - rig.surface().window().start_ms) / day_ms;
  CHECK_THAT(moved, WithinAbs(100.0 / width, 0.001));
  CHECK_THAT(length_ms(rig), WithinRel(day_ms, 0.001));
  CHECK(rig.surface().cursor().shown);
  CHECK_THAT(rig.surface().cursor().x, WithinAbs((width / 2.0) + 100.0, 1.0));
  rig.harness().release(from + QPointF{100.0, 0.0});
  run_out(rig);
  CHECK(rig.surface().cursor().shown);
}

TEST_CASE("A drag let go in motion runs out like the map's",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  rig.chart().zoomAt(0.5, 0.1);
  rig.settle();
  QObject* const motion = rig.harness().find_object("chartMotion");
  REQUIRE(motion != nullptr);
  const double start = rig.surface().window().start_ms;
  const double length = length_ms(rig);
  // Two plot widths a second: 0.4 of one in all.
  REQUIRE(QMetaObject::invokeMethod(motion, "fling", 2.0));
  run_out(rig);
  CHECK_THAT((rig.surface().window().start_ms - start) / length,
             WithinAbs(0.4, 0.001));
  // A hand that rested lets it lie.
  REQUIRE(QMetaObject::invokeMethod(motion, "fling", 0.001));
  CHECK_FALSE(motion->property("moving").toBool());
  // And a press stops it.
  REQUIRE(QMetaObject::invokeMethod(motion, "fling", 2.0));
  REQUIRE(motion->property("moving").toBool());
  rig.harness().press(at(rig, 0.5));
  CHECK_FALSE(motion->property("moving").toBool());
  rig.harness().release(at(rig, 0.5));
}

TEST_CASE("Ctrl with the wheel zooms about the pointer", "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  const double whole = length_ms(rig);
  const double under = time_at(rig, 0.25);

  rig.harness().wheel(at(rig, 0.25), 120, Qt::ControlModifier);
  rig.harness().wheel(at(rig, 0.25), 120, Qt::ControlModifier);
  run_out(rig);
  CHECK_THAT(length_ms(rig), WithinRel(whole * std::pow(1.0015, -240.0), 1e-3));
  CHECK_THAT(time_at(rig, 0.25), WithinAbs(under, 1000.0));

  rig.harness().wheel(at(rig, 0.25), -240, Qt::ControlModifier);
  run_out(rig);
  CHECK(rig.surface().window().at_full_span);
}

TEST_CASE("The wheel alone is not the chart's", "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  rig.harness().wheel(at(rig, 0.25), 120);
  rig.harness().wheel(at(rig, 0.25), 120, Qt::ShiftModifier);
  run_out(rig);
  CHECK(rig.surface().window().at_full_span);
}

TEST_CASE("A pinch zooms about its place, at once", "[ui][chart_view]") {
  const std::unique_ptr<QPointingDevice> touchpad = test_touchpad();
  ChartViewRig rig{whole_gauge()};
  const double whole = length_ms(rig);
  const double under = time_at(rig, 0.75);
  rig.harness().pinch(at(rig, 0.75), 2.0, *touchpad);
  rig.settle();
  CHECK_THAT(length_ms(rig), WithinRel(whole / 2.0, 1e-3));
  CHECK_THAT(time_at(rig, 0.75), WithinAbs(under, 1000.0));
}

TEST_CASE("A pinch that moves takes the data along", "[ui][chart_view]") {
  const std::unique_ptr<QPointingDevice> touchpad = test_touchpad();
  ChartViewRig rig{whole_gauge()};
  rig.chart().zoomAt(0.5, 0.5);
  rig.settle();
  const double length = length_ms(rig);
  const double under = time_at(rig, 0.6);
  rig.harness().pinch(at(rig, 0.6), at(rig, 0.4), 2.0, *touchpad);
  rig.settle();
  CHECK_THAT(length_ms(rig), WithinRel(length / 2.0, 1e-3));
  CHECK_THAT(time_at(rig, 0.4), WithinAbs(under, 1000.0));
}

TEST_CASE("New content stops a window in motion", "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  QObject* const motion = rig.harness().find_object("chartMotion");
  REQUIRE(motion != nullptr);
  rig.harness().wheel(at(rig, 0.25), 120, Qt::ControlModifier);
  REQUIRE(motion->property("moving").toBool());
  rig.chart().set_content(whole_gauge(), app::Reset{});
  CHECK_FALSE(motion->property("moving").toBool());
}

// ---- Keys ----

TEST_CASE("The chart is one tab stop, with its focus ring",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  rig.chart().zoomAt(0.5, 0.5);  // the pill is there, and no stop
  rig.settle();
  focus_view(rig);
  CHECK(rig.all("focusRing").size() == 1);
  mov::test::tab(rig.harness());
  CHECK(rig.view().hasActiveFocus());  // round to the only one
  CHECK(rig.harness().accessibility_tree().contains(
      QStringLiteral("Chart \"Water level chart, Pensacola\" focused")));
}

TEST_CASE("A press focuses the chart quietly", "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  REQUIRE(rig.harness().show());
  rig.harness().click(at(rig, 0.5));
  CHECK(rig.view().hasActiveFocus());
  CHECK(rig.all("focusRing").isEmpty());
}

TEST_CASE("The arrows move the crosshair, and Escape clears it",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  focus_view(rig);
  press_key(rig, Qt::Key_Right);
  REQUIRE(rig.surface().cursor().keyed);
  CHECK(rig.surface().cursor().time_text ==
        QStringLiteral("Dec 20, 12:00 CST"));  // the middle
  press_key(rig, Qt::Key_Right);
  CHECK(rig.surface().cursor().time_text ==
        QStringLiteral("Dec 20, 12:06 CST"));
  press_key(rig, Qt::Key_Left);
  press_key(rig, Qt::Key_Left);
  CHECK(rig.surface().cursor().time_text ==
        QStringLiteral("Dec 20, 11:54 CST"));
  press_key(rig, Qt::Key_Right, Qt::ShiftModifier);
  const QString tick_on = rig.surface().cursor().time_text;
  CHECK(tick_on == QStringLiteral("Dec 20, 23:54 CST"));
  press_key(rig, Qt::Key_Left, Qt::ShiftModifier);
  CHECK(rig.surface().cursor().time_text ==
        QStringLiteral("Dec 20, 11:54 CST"));
  CHECK(rig.all("readoutCard").size() == 1);

  // A shortcut's keys are not the chart's.
  press_key(rig, Qt::Key_Right, Qt::ControlModifier);
  CHECK(rig.surface().cursor().time_text ==
        QStringLiteral("Dec 20, 11:54 CST"));
  press_key(rig, Qt::Key_Escape);
  CHECK_FALSE(rig.surface().cursor().shown);
  CHECK(rig.all("readoutCard").isEmpty());
}

TEST_CASE("The keys zoom and pan, and the description follows at once",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  focus_view(rig);
  const double whole = length_ms(rig);
  const QString all = rig.chart().description();

  press_key(rig, Qt::Key_Plus, Qt::ShiftModifier);
  CHECK_THAT(length_ms(rig), WithinRel(whole / 2.0, 1e-6));
  CHECK(rig.chart().description() != all);
  const app::ChartWindow middle = rig.surface().window();
  CHECK_THAT(middle.start_ms - middle.span_start_ms,
             WithinRel(whole / 4.0, 1e-6));
  press_key(rig, Qt::Key_Equal);
  CHECK_THAT(length_ms(rig), WithinRel(whole / 4.0, 1e-6));
  press_key(rig, Qt::Key_Minus);
  CHECK_THAT(length_ms(rig), WithinRel(whole / 2.0, 1e-6));

  press_key(rig, Qt::Key_PageDown);
  CHECK(rig.surface().window().end_ms == middle.span_end_ms);
  press_key(rig, Qt::Key_PageUp);
  CHECK_THAT(rig.surface().window().start_ms, WithinRel(middle.start_ms, 1e-9));
  press_key(rig, Qt::Key_Home);
  CHECK(rig.surface().window().start_ms == middle.span_start_ms);
  press_key(rig, Qt::Key_End);
  CHECK(rig.surface().window().end_ms == middle.span_end_ms);
  press_key(rig, Qt::Key_0);
  CHECK(rig.surface().window().at_full_span);
  CHECK(rig.chart().description() == all);

  // About the crosshair where there is one.
  press_key(rig, Qt::Key_Right);
  for (int i = 0; i < 5; ++i) {
    press_key(rig, Qt::Key_Left, Qt::ShiftModifier);
  }
  REQUIRE(rig.surface().cursor().shown);
  const double x = rig.surface().cursor().x;
  REQUIRE(x < rig.plot(0).width() / 4.0);
  const double across = x / rig.plot(0).width();
  const double under = time_at(rig, across);
  press_key(rig, Qt::Key_Plus);
  CHECK(rig.surface().cursor().shown);
  CHECK_THAT(rig.surface().cursor().x, WithinAbs(x, 0.01));
  CHECK_THAT(time_at(rig, across), WithinAbs(under, 1000.0));
}

TEST_CASE("The keyboard's readout is announced once, where it settles",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  focus_view(rig);
  const Announcements announcements;
  // A hover says nothing: nothing has come when the keys' has.
  hover(rig, 0.2);
  // As a held key does it, out of the window at that: every step a frame.
  rig.chart().zoomAt(0.5, 0.05);
  for (int i = 0; i < 30; ++i) {
    press_key(rig, Qt::Key_Right);
  }
  REQUIRE(announcements.heard().empty());
  REQUIRE(mov::test::drive_until(
      [&] { return not announcements.heard().empty(); }, 5s));
  REQUIRE(announcements.heard().size() == 1);
  CHECK(announcements.heard().front().message ==
        rig.surface().cursor().description);
  CHECK(announcements.heard().front().politeness ==
        QAccessible::AnnouncementPoliteness::Polite);

  press_key(rig, Qt::Key_Left);
  REQUIRE(mov::test::drive_until(
      [&] { return announcements.heard().size() == 2; }, 5s));
  CHECK(announcements.heard().back().message ==
        rig.surface().cursor().description);
}

TEST_CASE("A chart that lost the focus announces nothing more",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  focus_view(rig);
  const Announcements announcements;
  press_key(rig, Qt::Key_Right);
  rig.view().setFocus(false);
  REQUIRE_FALSE(rig.view().hasActiveFocus());
  const QObject* const announcer = rig.harness().find_object("chartAnnouncer");
  REQUIRE(announcer != nullptr);
  REQUIRE(announcer->property("running").toBool());
  REQUIRE(mov::test::drive_until(
      [&] { return not announcer->property("running").toBool(); }, 5s));
  CHECK(announcements.heard().empty());
}

// ---- The pill ----

TEST_CASE("While zoomed a pill names the window and gives the range back",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  CHECK(rig.all("zoomPill").isEmpty());
  rig.chart().zoomAt(0.5, 0.5);
  rig.settle();
  const QQuickItem& pill = only(rig, "zoomPill");
  CHECK(text_of(only(rig, "zoomPillText")) ==
        QStringLiteral("Showing Dec 19, 18:00 to Dec 21, 06:00"));
  const QRectF plot = rig.plot(0);
  const QRectF place = rig.place(pill);
  CHECK(place.right() == plot.right());
  CHECK(place.top() >= plot.top());
  CHECK(place.bottom() <= plot.top() + 34.0);
  CHECK(pill.height() >= mov::test::minimum_target);
  INFO(rig.harness().accessibility_tree().toStdString());
  CHECK(rig.harness().accessibility_tree().contains(
      QStringLiteral("Button \"Showing ") + rig.surface().window().full_text +
      QStringLiteral(", reset\"")));

  // The card stands under it, and the pointer on it hides the crosshair.
  hover(rig, 0.6);
  CHECK(rig.place(only(rig, "readoutCard")).top() >= place.bottom());
  rig.harness().hover(pill);
  rig.settle();
  CHECK_FALSE(rig.surface().cursor().shown);

  rig.harness().click(pill);
  rig.settle();
  CHECK(rig.surface().window().at_full_span);
  CHECK(rig.all("zoomPill").isEmpty());
}

TEST_CASE("The pill leaves Showing out where the plot is too narrow",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  rig.chart().zoomAt(0.5, 0.5);
  REQUIRE(rig.view().setProperty("width", 260.0));
  rig.settle();
  CHECK(text_of(only(rig, "zoomPillText")) ==
        QStringLiteral("Dec 19, 18:00 to Dec 21, 06:00"));
  CHECK(rig.place(only(rig, "zoomPill")).left() >= rig.plot(0).left());
}

// ---- Now ----

TEST_CASE("A line marks now in every pane, labelled in the first",
          "[ui][chart_view]") {
  ChartViewRig rig{into_the_future(24h), chart::t0 + 72h};
  rig.chart().setVisible(chart::gauge::residual, true);
  rig.settle();
  const auto lines = rig.all("nowLine");
  REQUIRE(lines.size() == 2);
  for (const int row : {0, 1}) {
    const QRectF plot = rig.plot(row);
    const QRectF line = rig.place(*lines[row]);
    CHECK_THAT(line.center().x(),
               WithinAbs(plot.left() + (0.75 * plot.width()), 1.0));
    CHECK(line.top() == plot.top());
    CHECK(line.bottom() == plot.bottom());
  }
  const QRectF label = rig.place(only(rig, "nowLabel"));
  CHECK(label.left() >= rig.place(*lines[0]).right());
  CHECK(label.bottom() <= rig.plot(0).top() + 16.0);
  CHECK(rig.all("nowAxisLabel").isEmpty());

  // Behind the hand's crosshair the values to come: a prediction only.
  hover(rig, 0.9);
  CHECK(card_rows(rig).front() == QStringLiteral("Observed: —"));
}

TEST_CASE("Near the plot's end Now stands left of its line",
          "[ui][chart_view]") {
  ChartViewRig rig{into_the_future(1h), chart::t0 + 72h};
  const QRectF label = rig.place(only(rig, "nowLabel"));
  CHECK(label.right() <= rig.place(only(rig, "nowLine")).left());
}

TEST_CASE("While zoomed Now stands on the time axis, and no label under it",
          "[ui][chart_view]") {
  ChartViewRig rig{into_the_future(24h), chart::t0 + 72h};
  rig.chart().zoomAt(0.75, 0.5);
  rig.settle();
  int displaced = 0;
  for (int step = 0; step < 20; ++step) {
    CHECK(rig.all("nowLabel").isEmpty());
    const QRectF line = rig.place(only(rig, "nowLine"));
    const QRectF label = rig.place(only(rig, "nowAxisLabel"));
    CAPTURE(step, line.center().x(), label.left(), label.right());
    CHECK_THAT(label.center().x(), WithinAbs(line.center().x(), 1.5));
    CHECK(label.top() >= rig.plot(0).bottom());
    for (const QQuickItem* const other : rig.all("timeLabel")) {
      const QRectF tick = rig.place(*other);
      CHECK((tick.right() <= label.left() - 7.0 or
             tick.left() >= label.right() + 7.0));
    }
    displaced += static_cast<int>(rig.all("timeMark").size() -
                                  rig.all("timeLabel").size());
    rig.chart().panBy(-0.01);
    rig.settle();
  }
  CHECK(displaced > 0);
}
