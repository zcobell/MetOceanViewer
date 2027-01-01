// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Details panel's chart under the hand (src/ui/qml/chart/;
// docs/chart-design.md §7.1, §7.5): the crosshair and its readout card, the
// gestures, the keys and what they announce, the zoom pill and the line at now.
// Its pixels: test_chart_interaction_pixels.cpp (label gui).

#include <QColor>
#include <QCoreApplication>
#include <QEvent>
#include <QEventPoint>
#include <QKeyEvent>
#include <QList>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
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
#include "mov/test/pointer.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/line_style.hpp"
#include "window_activation.hpp"

namespace app = mov::app;
namespace chart = mov::test::chart;
namespace core = mov::core;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using mov::test::Announcements;
using mov::test::chart_view::ChartViewRig;
using mov::test::chart_view::texts;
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

/// Both fingers down at once at `left` and `right` of the first plot's width,
/// or one after the other, and spread by 60 px each. They stay down, at the
/// places returned.
struct TwoFingers {
  QPointF left;
  QPointF right;
};
[[nodiscard]] TwoFingers spread(ChartViewRig& rig, TwoFingers at) {
  mov::test::Pointer& hand = rig.harness().pointer();
  for (int i = 0; i < 10; ++i) {
    at.left.rx() -= 6.0;
    at.right.rx() += 6.0;
    hand.touch({{.id = 1, .at = at.left, .state = QEventPoint::Updated},
                {.id = 2, .at = at.right, .state = QEventPoint::Updated}});
    rig.settle();
  }
  return at;
}

/// Where the chart's window starts, drawn or not yet.
[[nodiscard]] core::Time window_start(ChartViewRig& rig) {
  return mov::test::must(rig.chart().viewport()).window().begin();
}

/// Whether the window moves by itself.
[[nodiscard]] bool in_motion(ChartViewRig& rig) {
  const QObject* const motion = rig.harness().find_object("chartMotion");
  REQUIRE(motion != nullptr);
  return motion->property("moving").toBool();
}

/// Waits, the button down, until the chart takes the hand to rest.
void rest(ChartViewRig& rig) {
  const QObject* const hand = rig.harness().find_object("handMoves");
  REQUIRE(hand != nullptr);
  REQUIRE(mov::test::drive_until(
      [&] { return not hand->property("running").toBool(); }, 5s));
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
  // The dash tells Predicted apart without a color (P10).
  const auto marks = rig.all("readoutRow");
  REQUIRE(marks.size() == 3);
  CHECK(ChartViewRig::all(*marks[0], "swatchBar").size() == 1);
  CHECK(ChartViewRig::all(*marks[1], "swatchBar").size() == 2);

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

TEST_CASE("The readout's marks have the pattern of a layer's lines",
          "[ui][chart_view]") {
  struct Case {
    mov::view::LineStyle style;
    int bars;
    double width;
  };
  const Case c = GENERATE(Case{mov::view::LineStyle::solid, 1, 12.0},
                          Case{mov::view::LineStyle::long_dashes, 2, 10.0},
                          Case{mov::view::LineStyle::dotted, 6, 2.0});
  ChartViewRig rig{whole_gauge().with_line(c.style)};
  hover(rig, 0.25, 0.5);
  const auto rows = rig.all("readoutRow");
  REQUIRE(rows.size() == 3);
  const auto marks = ChartViewRig::all(*rows[0], "swatchBar");
  CHECK(marks.size() == c.bars);
  REQUIRE_FALSE(marks.isEmpty());
  CHECK(marks.front()->width() == c.width);
  // Predicted keeps its short dashes, which no style is.
  const auto predicted = ChartViewRig::all(*rows[1], "swatchBar");
  CHECK(predicted.size() == 2);
  CHECK(predicted.front()->width() == 5.0);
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

TEST_CASE("The crosshair stays under the pointer when the plots move",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  hover(rig, 0.5);
  const double under = rig.plot(0).left() + rig.surface().cursor().x;
  REQUIRE(rig.view().setProperty("width", 300.0));
  rig.settle();
  CHECK_THAT(rig.plot(0).left() + rig.surface().cursor().x,
             WithinAbs(under, 0.01));
}

// ---- Gestures ----

TEST_CASE("The hand goes through the card and the pill", "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  mov::test::Pointer& hand = rig.harness().pointer();
  hover(rig, 0.25);
  // At one jump, or the card would keep out of its way.
  const QPointF on_card =
      rig.view().mapToScene(rig.place(only(rig, "readoutCard")).center());
  hand.wheel(on_card, 120, Qt::ControlModifier);
  run_out(rig);
  const double zoomed = length_ms(rig);
  CHECK(zoomed < 3.0 * day_ms * 0.9);
  hand.hover(on_card);
  rig.settle();
  CHECK_THAT(
      rig.surface().cursor().x,
      WithinAbs(rig.view().mapFromScene(on_card).x() - rig.plot(0).left(),
                1.0));

  hand.wheel(rig.view().mapToScene(rig.place(only(rig, "zoomPill")).center()),
             120, Qt::ControlModifier);
  run_out(rig);
  CHECK(length_ms(rig) < 0.9 * zoomed);
}

TEST_CASE("Content that comes in the middle of a drag", "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  rig.chart().zoomAt(0.5, 0.25);
  rig.settle();
  const QPointF from = at(rig, 0.5);
  mov::test::Pointer& hand = rig.harness().pointer();
  hand.hold_after_drag(from, {40.0, 0.0});
  rig.settle();
  const auto drag_on = [&] {
    for (int px = 44; px <= 100; px += 4) {
      hand.drag_to(from + QPointF{static_cast<double>(px), 0.0});
      rig.settle();
    }
  };
  SECTION("the same in other units: it goes on under the hand") {
    chart::show_next(rig.chart(), whole_gauge());
    rig.settle();
    const double start = rig.surface().window().start_ms;
    drag_on();
    CHECK_THAT((start - rig.surface().window().start_ms) / length_ms(rig),
               WithinAbs(60.0 / rig.plot(0).width(), 0.001));
  }
  SECTION("another range: all of it, whatever the hand does") {
    rig.chart().set_content(whole_gauge(), app::Reset{});
    rig.settle();
    drag_on();
    CHECK(rig.surface().window().at_full_span);
  }
}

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
    rig.harness().pointer().drag_to(from +
                                    QPointF{static_cast<double>(px), 0.0});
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

TEST_CASE("A drag let go in motion runs on the hand's way",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  rig.chart().zoomAt(0.5, 0.1);
  rig.settle();
  const QPointF from = at(rig, 0.3);
  const QPointF by{100.0, 0.0};
  rig.harness().pointer().hold_after_drag(from, by);
  const core::Time held = window_start(rig);
  // At once: the hand rests after 60 ms of real time.
  rig.harness().release(from + by);
  REQUIRE(in_motion(rig));
  run_out(rig);
  // 10 px in 16 ms: a fifth of a second's way, 125 px.
  const double on =
      static_cast<double>((held - window_start(rig)).count()) / length_ms(rig);
  CHECK(on > 50.0 / rig.plot(0).width());
  CHECK(on < 130.0 / rig.plot(0).width());
}

TEST_CASE("A drag that came to rest lies where it was put",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  rig.chart().zoomAt(0.5, 0.1);
  rig.settle();
  rig.harness().pointer().hold_after_drag(at(rig, 0.3), {100.0, 0.0});
  rest(rig);
  rig.harness().release(at(rig, 0.3) + QPointF{100.0, 0.0});
  CHECK_FALSE(in_motion(rig));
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

  rig.harness().pointer().wheel(at(rig, 0.25), 120, Qt::ControlModifier);
  rig.harness().pointer().wheel(at(rig, 0.25), 120, Qt::ControlModifier);
  run_out(rig);
  CHECK_THAT(length_ms(rig), WithinRel(whole * std::pow(1.0015, -240.0), 1e-3));
  CHECK_THAT(time_at(rig, 0.25), WithinAbs(under, 1000.0));

  rig.harness().pointer().wheel(at(rig, 0.25), -240, Qt::ControlModifier);
  run_out(rig);
  CHECK(rig.surface().window().at_full_span);
}

TEST_CASE("Two fingers with Ctrl zoom as the wheel does", "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  const double whole = length_ms(rig);
  rig.harness().pointer().scroll(at(rig, 0.25), 120, Qt::ControlModifier);
  run_out(rig);
  CHECK(length_ms(rig) < 0.9 * whole);
}

TEST_CASE("What moves the window at once stops one in motion",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  rig.chart().zoomAt(0.5, 0.5);
  rig.settle();
  focus_view(rig);
  mov::test::Pointer& hand = rig.harness().pointer();
  hand.wheel(at(rig, 0.25), 240, Qt::ControlModifier);
  REQUIRE(in_motion(rig));
  SECTION("a key") {
    press_key(rig, Qt::Key_0);
    run_out(rig);
    CHECK(rig.surface().window().at_full_span);
  }
  SECTION("the pill") {
    rig.harness().click(only(rig, "zoomPill"));
    run_out(rig);
    CHECK(rig.surface().window().at_full_span);
  }
  SECTION("a pinch") {
    hand.pinch(at(rig, 0.25), 1.1);
    CHECK_FALSE(in_motion(rig));
  }
}

TEST_CASE("The wheel alone is not the chart's", "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  rig.harness().pointer().wheel(at(rig, 0.25), 120);
  rig.harness().pointer().wheel(at(rig, 0.25), 120, Qt::ShiftModifier);
  run_out(rig);
  CHECK(rig.surface().window().at_full_span);
}

TEST_CASE("A pinch zooms about its place, at once", "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  const double whole = length_ms(rig);
  const double under = time_at(rig, 0.75);
  rig.harness().pointer().pinch(at(rig, 0.75), 2.0);
  rig.settle();
  CHECK_THAT(length_ms(rig), WithinRel(whole / 2.0, 1e-3));
  CHECK_THAT(time_at(rig, 0.75), WithinAbs(under, 1000.0));
}

// The three ways to a pinch on a touch screen.
TEST_CASE("Two fingers on a touch screen zoom, together or one by one",
          "[ui][chart_view]") {
  const bool together = GENERATE(true, false);
  CAPTURE(together);
  ChartViewRig rig{whole_gauge()};
  rig.chart().zoomAt(0.5, 0.5);
  rig.settle();
  const double length = length_ms(rig);
  mov::test::Pointer& hand = rig.harness().pointer();
  TwoFingers fingers{.left = at(rig, 0.3), .right = at(rig, 0.5)};
  const double apart = fingers.right.x() - fingers.left.x();
  if (not together) {
    hand.touch({{.id = 1, .at = fingers.left, .state = QEventPoint::Pressed}});
  }
  hand.touch(
      {{.id = 1,
        .at = fingers.left,
        .state = together ? QEventPoint::Pressed : QEventPoint::Stationary},
       {.id = 2, .at = fingers.right, .state = QEventPoint::Pressed}});
  fingers = spread(rig, fingers);
  // By as much as the fingers, less what Qt takes to see a pinch in it.
  const double zoomed = length_ms(rig) / length;
  CHECK(zoomed < 0.6);
  CHECK(zoomed > 0.9 * apart / (apart + 120.0));

  // One finger goes and the other stays: no jump. If it was there first it
  // pans on, by its own way; Qt gives the drag no finger that came with
  // another.
  hand.touch({{.id = 1, .at = fingers.left, .state = QEventPoint::Stationary},
              {.id = 2, .at = fingers.right, .state = QEventPoint::Released}});
  rig.settle();
  CHECK_FALSE(in_motion(rig));
  const double left_alone = rig.surface().window().start_ms;
  for (int i = 1; i <= 40; ++i) {
    hand.touch({{.id = 1,
                 .at = fingers.left + QPointF{1.0 * i, 0.0},
                 .state = QEventPoint::Updated}});
    rig.settle();
  }
  const double way =
      (left_alone - rig.surface().window().start_ms) / length_ms(rig);
  CHECK_THAT(way, WithinAbs(together ? 0.0 : 40.0 / rig.plot(0).width(), 0.03));
  hand.touch({{.id = 1,
               .at = fingers.left + QPointF{40.0, 0.0},
               .state = QEventPoint::Released}});
  run_out(rig);
}

TEST_CASE("A finger that drags is joined by another: a pinch, and no run-on",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  rig.chart().zoomAt(0.5, 0.5);
  rig.settle();
  mov::test::Pointer& hand = rig.harness().pointer();
  TwoFingers fingers{.left = at(rig, 0.4), .right = at(rig, 0.7)};
  hand.touch({{.id = 1, .at = fingers.left, .state = QEventPoint::Pressed}});
  const double start = rig.surface().window().start_ms;
  for (int i = 0; i < 10; ++i) {
    fingers.left.rx() -= 6.0;
    hand.touch({{.id = 1, .at = fingers.left, .state = QEventPoint::Updated}});
    rig.settle();
  }
  CHECK(rig.surface().window().start_ms > start);
  CHECK_FALSE(in_motion(rig));

  // Two fingers that rest hold the window.
  hand.touch({{.id = 1, .at = fingers.left, .state = QEventPoint::Stationary},
              {.id = 2, .at = fingers.right, .state = QEventPoint::Pressed}});
  CHECK_FALSE(in_motion(rig));
  const double length = length_ms(rig);
  fingers = spread(rig, fingers);
  CHECK(length_ms(rig) < 0.8 * length);
  hand.touch({{.id = 1, .at = fingers.left, .state = QEventPoint::Released},
              {.id = 2, .at = fingers.right, .state = QEventPoint::Released}});
  CHECK_FALSE(in_motion(rig));
}

TEST_CASE("New content stops a window in motion", "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  QObject* const motion = rig.harness().find_object("chartMotion");
  REQUIRE(motion != nullptr);
  rig.harness().pointer().wheel(at(rig, 0.25), 120, Qt::ControlModifier);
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
  // The press is forgotten with the focus: Tab shows the ring.
  rig.view().setFocus(false);
  mov::test::tab(rig.harness());
  REQUIRE(rig.view().hasActiveFocus());
  CHECK(rig.all("focusRing").size() == 1);
}

TEST_CASE("The chart's ring is as it was when the user comes back",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  REQUIRE(rig.harness().show());
  QQuickWindow& window = rig.harness().window();
  rig.harness().click(at(rig, 0.5));
  mov::test::leave_application(window);
  mov::test::return_to_application(window);
  CHECK(rig.view().hasActiveFocus());
  CHECK(rig.all("focusRing").isEmpty());

  rig.view().setFocus(false);
  mov::test::tab(rig.harness());
  mov::test::leave_application(window);
  mov::test::return_to_application(window);
  CHECK(rig.view().hasActiveFocus());
  CHECK(rig.all("focusRing").size() == 1);
}

TEST_CASE("The arrows move the crosshair, and Shift by a time step",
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
}

TEST_CASE("A shortcut's keys are not the chart's", "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  focus_view(rig);
  for (const Qt::KeyboardModifier held :
       {Qt::ControlModifier, Qt::AltModifier, Qt::MetaModifier}) {
    press_key(rig, Qt::Key_Right, held);
    press_key(rig, Qt::Key_Plus, held);
  }
  CHECK(not rig.surface().cursor().shown);
  CHECK(rig.surface().window().at_full_span);
}

TEST_CASE("Escape takes the keyboard's crosshair, else it is another's",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  focus_view(rig);
  const auto escape_taken = [&rig] {
    QKeyEvent key{QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier};
    QCoreApplication::sendEvent(&rig.view(), &key);
    rig.settle();
    return key.isAccepted();
  };
  press_key(rig, Qt::Key_Right);
  CHECK(escape_taken());
  CHECK_FALSE(rig.surface().cursor().shown);
  CHECK(rig.all("readoutCard").isEmpty());
  CHECK_FALSE(escape_taken());
  // Over the pointer's too, which stays.
  hover(rig, 0.4);
  CHECK_FALSE(escape_taken());
  CHECK(rig.surface().cursor().shown);
  // And after the window has left the keyboard's.
  rig.chart().zoomAt(0.0, 0.2);
  press_key(rig, Qt::Key_Right);
  REQUIRE(rig.surface().cursor().keyed);
  press_key(rig, Qt::Key_End);
  CHECK_FALSE(rig.surface().cursor().shown);
  CHECK_FALSE(escape_taken());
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
}

TEST_CASE("The keys zoom about the crosshair where there is one",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  focus_view(rig);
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

// The plots move under a pointer that rests, when their labels need another
// gutter.
TEST_CASE("A gutter that grows leaves the keyboard its crosshair",
          "[ui][chart_view]") {
  auto specs = chart::gauge_specs();
  specs.resize(1);
  specs[chart::gauge::observed].sample = [](std::size_t i) {
    return core::finite_or_missing(0.9 *
                                   std::sin(static_cast<double>(i) / 19.76));
  };
  ChartViewRig rig{mov::test::chart_view::all_shown(specs)};
  REQUIRE(rig.harness().show());
  hover(rig, 0.5, 0.8);
  rig.harness().click(at(rig, 0.5, 0.8));
  for (int i = 0; i < 9; ++i) {
    press_key(rig, Qt::Key_Right);
  }
  const QString time = rig.surface().cursor().time_text;
  const double gutter = rig.plot(0).left();
  for (int i = 0; i < 6; ++i) {
    press_key(rig, Qt::Key_Plus);
  }
  REQUIRE(rig.plot(0).left() > gutter);
  CHECK(rig.surface().cursor().keyed);
  CHECK(rig.surface().cursor().time_text == time);
  press_key(rig, Qt::Key_0);
  REQUIRE(rig.plot(0).left() == gutter);
  CHECK(rig.surface().cursor().keyed);
  CHECK(rig.surface().cursor().time_text == time);
  // The hand takes it.
  hover(rig, 0.51, 0.8);
  CHECK_FALSE(rig.surface().cursor().keyed);
}

TEST_CASE("A pill that comes and goes leaves the keyboard its crosshair",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  REQUIRE(rig.harness().show());
  hover(rig, 0.8, 0.1);
  rig.harness().click(at(rig, 0.8, 0.1));
  press_key(rig, Qt::Key_Right);
  const QString time = rig.surface().cursor().time_text;
  press_key(rig, Qt::Key_Plus);
  // The pointer is on it, as a frame on the screen finds.
  const QQuickItem& pill = only(rig, "zoomPill");
  rig.harness().pointer().rest();
  REQUIRE(pill.property("hovered").toBool());
  rig.settle();
  CHECK(rig.surface().cursor().keyed);
  press_key(rig, Qt::Key_0);
  REQUIRE(rig.all("zoomPill").isEmpty());
  rig.harness().pointer().rest();
  rig.settle();
  CHECK(rig.surface().cursor().keyed);
  CHECK(rig.surface().cursor().time_text == time);
}

// When, and what: tests/app/test_chart_surface.cpp.
TEST_CASE("What the keyboard did is announced while the chart has the focus",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  focus_view(rig);
  const Announcements announcements;
  constexpr auto rest_time = app::ChartSurface::announce_time;
  press_key(rig, Qt::Key_Right);
  CHECK(announcements.heard().empty());

  SECTION("the crosshair's readout") {
    rig.advance(rest_time);
    REQUIRE(announcements.heard().size() == 1);
    CHECK(announcements.heard().front().message ==
          rig.surface().cursor().description);
    CHECK(announcements.heard().front().politeness ==
          QAccessible::AnnouncementPoliteness::Polite);
    // Every key that moves the window says where it is now.
    std::size_t heard = 1;
    for (const Qt::Key key :
         {Qt::Key_Plus, Qt::Key_Plus, Qt::Key_Minus, Qt::Key_PageUp,
          Qt::Key_PageDown, Qt::Key_Home, Qt::Key_End, Qt::Key_0}) {
      CAPTURE(static_cast<int>(key));
      press_key(rig, key);
      CHECK(announcements.heard().size() == heard);
      rig.advance(rest_time);
      ++heard;
      REQUIRE(announcements.heard().size() == heard);
      CHECK(announcements.heard().back().message ==
            rig.surface().window().full_text);
    }
  }
  SECTION("not once the focus has gone") {
    rig.view().setFocus(false);
    REQUIRE_FALSE(rig.view().hasActiveFocus());
    rig.advance(rest_time);
    CHECK(announcements.heard().empty());
  }
  // A hidden item keeps its focus.
  SECTION("not once the chart is hidden") {
    REQUIRE(rig.view().setProperty("visible", false));
    rig.advance(rest_time);
    CHECK(announcements.heard().empty());
  }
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
}

TEST_CASE("After now the card has a prediction only", "[ui][chart_view]") {
  ChartViewRig rig{into_the_future(24h), chart::t0 + 72h};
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

TEST_CASE("The minute moves Now into a tick's label, whose place it takes",
          "[ui][chart_view]") {
  // Now is eight hours before a midnight, and then at it. How many labels
  // stand about them is up to the width of the system's text.
  ChartViewRig rig{into_the_future(24h), chart::t0 + 64h};
  rig.chart().zoomAt(0.75, 0.5);
  rig.settle();
  const auto midnight_named = [&rig] {
    return texts(rig.all("timeLabel")).contains(QStringLiteral("Dec 22"));
  };
  CAPTURE(texts(rig.all("timeLabel")).join(u'|').toStdString());
  CHECK(midnight_named());
  const double from = rig.surface().now().x;
  rig.advance(8h);
  REQUIRE(rig.surface().now().x > from);
  CHECK_FALSE(midnight_named());
  const QRectF now = rig.place(only(rig, "nowAxisLabel"));
  for (const QQuickItem* const other : rig.all("timeLabel")) {
    CHECK_FALSE(rig.place(*other).intersects(now));
  }
}
