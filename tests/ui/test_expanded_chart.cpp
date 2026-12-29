// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The expanded chart (docs/chart-design.md §7.2) over a real Chart: the panes'
// shares, the legend, the time flag, the pill's place, the overview brush, and
// how it opens and closes. The shell's part, the Expand button and Enter, is in
// test_shell.cpp.

#include <QAccessible>
#include <QColor>
#include <QEventPoint>
#include <QList>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <Qt>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "chart_view_rig.hpp"
#include "control_checklist.hpp"
#include "expanded_chart_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "mov/test/pointer.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/series_display.hpp"

namespace app = mov::app;
namespace chart = mov::test::chart;
namespace core = mov::core;
using Catch::Matchers::WithinAbs;
using mov::test::item_named;
using mov::test::chart_view::all_shown;
using mov::test::chart_view::ChartViewRig;
using mov::test::chart_view::whole_gauge;
using mov::test::expanded_chart::ExpandedRig;
using mov::test::expanded_chart::Window;
using namespace std::chrono_literals;

namespace {

[[nodiscard]] QString text_of(const QQuickItem& item) {
  return item.property("text").toString();
}

[[nodiscard]] QStringList texts(const QList<QQuickItem*>& items) {
  QStringList out;
  for (const QQuickItem* const item : items) {
    out << text_of(*item);
  }
  return out;
}

/// The window, drawn or not yet.
[[nodiscard]] core::TimeRange window_of(ChartViewRig& rig) {
  return mov::test::must(rig.chart().viewport()).window();
}

/// Where the whole range ends.
[[nodiscard]] core::Time span_end(ChartViewRig& rig) {
  return mov::test::must(rig.chart().viewport()).span().end();
}

/// The gauge's water level, its residual and a temperature: three panes.
[[nodiscard]] app::ChartContent three_axes() {
  auto specs = chart::gauge_specs();
  specs.push_back({.role = mov::view::SeriesRole::other,
                   .quantity = core::Quantity::air_temperature,
                   .unit = core::TemperatureUnit::celsius});
  return all_shown(specs);
}

/// And another product's difference: four.
[[nodiscard]] app::ChartContent four_axes() {
  auto specs = chart::gauge_specs();
  specs.push_back({.role = mov::view::SeriesRole::other,
                   .quantity = core::Quantity::air_temperature,
                   .unit = core::TemperatureUnit::celsius});
  specs.push_back({.role = mov::view::SeriesRole::other,
                   .quantity = core::Quantity::wind_speed,
                   .unit = core::SpeedUnit::meter_per_second});
  return all_shown(specs);
}

/// Hovers the first plot at a share of its width.
void hover(ExpandedRig& rig, double across) {
  const QRectF plot = rig.plot(0);
  rig.harness().hover(rig.view().mapToScene(
      QPointF{plot.left() + (across * plot.width()), plot.center().y()}));
  rig.settle();
}

/// Drags in the overview from a share of its width by one, slowly.
void drag_brush(ExpandedRig& rig, double from, double by) {
  const QPointF start = rig.on_strip(from);
  mov::test::Pointer& hand = rig.harness().pointer();
  hand.press(start);
  for (int i = 1; i <= 10; ++i) {
    hand.drag_to(start + QPointF{by * rig.strip().width() * i / 10.0, 0.0});
    if (i % 3 == 0) {
      rig.settle();  // the others come before the next frame
    }
  }
  hand.release(start + QPointF{by * rig.strip().width(), 0.0});
  rig.settle();
}

/// Presses Escape, and waits until the dialog is gone.
void shut(ExpandedRig& rig) {
  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(mov::test::wait_until_closed(rig.dialog()));
  rig.settle();
}

/// The part that scrolls, how far it has, and how far it can.
struct Scrolling {
  const QQuickItem* item;

  [[nodiscard]] bool possible() const {
    return item->property("interactive").toBool();
  }
  [[nodiscard]] double at() const {
    return item->property("contentY").toDouble();
  }
  [[nodiscard]] double most() const {
    return item->property("contentHeight").toDouble() - item->height();
  }
};
[[nodiscard]] Scrolling panes_of(ExpandedRig& rig) {
  return {.item = mov::test::item_in(rig.view(), "panesScroller")};
}

/// Within a pixel of the overview, which is some 1,000 wide for 72 hours.
[[nodiscard]] bool near(core::Time at, core::Time expected) {
  return std::chrono::abs(at - expected) < 6min;
}

}  // namespace

// ---- Open and closed ----

TEST_CASE("The expanded chart takes the window, and the panel's rests",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  CHECK(rig.chart().panel()->active());
  CHECK_FALSE(rig.chart().expanded()->active());
  rig.chart().zoomAt(0.5, 0.5);

  rig.open();
  CHECK_FALSE(rig.chart().panel()->active());
  CHECK(rig.chart().expanded()->active());
  // 24 px of the window stay around it.
  const QRectF card =
      ExpandedRig::in_window(*mov::test::part(rig.dialog(), "background"));
  CHECK(card == QRectF{24.0, 24.0, 1232.0, 752.0});

  // The window goes with it, both ways.
  CHECK_FALSE(rig.surface().window().at_full_span);
  static_cast<void>(rig.chart().panel()->take_costs());
  rig.chart().panBy(0.25);
  rig.settle();
  CHECK(rig.chart().panel()->take_costs().drawings == 0);
  const app::ChartWindow left = rig.surface().window();

  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(mov::test::wait_until_closed(rig.dialog()));
  rig.settle();
  CHECK(rig.chart().panel()->active());
  CHECK_FALSE(rig.chart().expanded()->active());
  static_cast<void>(rig.turn());
  CHECK(rig.chart().panel()->window() == left);
}

TEST_CASE("The chart has the focus, which goes back to the opener",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  REQUIRE(rig.harness().show());
  const QQuickItem& opener = *item_named(rig.harness(), "opener");

  SECTION("from the keyboard, with rings") {
    mov::test::open_from_keyboard(rig.harness(), opener, rig.dialog());
    rig.settle();
    CHECK(rig.view().hasActiveFocus());
    CHECK(mov::test::focus_ring_shown(rig.view()));
    rig.harness().press_key(Qt::Key_Escape);
    REQUIRE(mov::test::wait_until_closed(rig.dialog()));
    CHECK(opener.hasActiveFocus());
    CHECK(mov::test::focus_ring_shown(opener));
  }
  SECTION("by a click, without") {
    rig.harness().click(opener);
    REQUIRE(mov::test::wait_until_opened(rig.dialog()));
    rig.settle();
    CHECK(rig.view().hasActiveFocus());
    CHECK_FALSE(mov::test::focus_ring_shown(rig.view()));
    rig.harness().click(*mov::test::item_in(
        *rig.harness().window().contentItem(), "closeButton"));
    REQUIRE(mov::test::wait_until_closed(rig.dialog()));
    CHECK(opener.hasActiveFocus());
    CHECK_FALSE(mov::test::focus_ring_shown(opener));
  }
  SECTION("from the panel's chart") {
    rig.panel().forceActiveFocus(Qt::TabFocusReason);
    rig.harness().press_key(Qt::Key_Return);
    REQUIRE(mov::test::wait_until_opened(rig.dialog()));
    rig.settle();
    CHECK(mov::test::focus_ring_shown(rig.view()));
    rig.harness().press_key(Qt::Key_Escape);
    REQUIRE(mov::test::wait_until_closed(rig.dialog()));
    CHECK(rig.panel().hasActiveFocus());
  }
}

TEST_CASE("Escape takes the keyboard's crosshair first, then the chart",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  REQUIRE(rig.harness().show());
  rig.open();
  const auto escape = [&rig] {
    rig.harness().press_key(Qt::Key_Escape);
    rig.settle();
  };
  SECTION("on the chart") {
    rig.harness().press_key(Qt::Key_Right);
    rig.settle();
    REQUIRE(rig.surface().cursor().keyed);
    escape();
    CHECK_FALSE(rig.surface().cursor().shown);
    CHECK(mov::test::is_open(rig.dialog()));
    escape();
    CHECK(mov::test::wait_until_closed(rig.dialog()));
  }
  SECTION("on a box of the legend") {
    rig.harness().press_key(Qt::Key_Right);
    item_named(rig.harness(), "legendSeries0")
        ->forceActiveFocus(Qt::TabFocusReason);
    rig.settle();
    escape();
    CHECK_FALSE(rig.surface().cursor().shown);
    CHECK(mov::test::is_open(rig.dialog()));
    escape();
    CHECK(mov::test::wait_until_closed(rig.dialog()));
  }
  SECTION("on Close") {
    rig.harness().press_key(Qt::Key_Right);
    mov::test::tab(rig.harness());
    rig.settle();
    REQUIRE_FALSE(rig.view().hasActiveFocus());
    REQUIRE(rig.surface().cursor().keyed);
    escape();
    CHECK_FALSE(rig.surface().cursor().shown);
    CHECK(mov::test::is_open(rig.dialog()));
    escape();
    CHECK(mov::test::wait_until_closed(rig.dialog()));
  }
  SECTION("the pointer's does not count") {
    hover(rig, 0.5);
    REQUIRE(rig.surface().cursor().shown);
    escape();
    CHECK(mov::test::wait_until_closed(rig.dialog()));
  }
}

TEST_CASE("No crosshair outlives the view that had it",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  REQUIRE(rig.harness().show());
  SECTION("the keyboard's in the expanded chart") {
    rig.open();
    rig.harness().press_key(Qt::Key_Right);
    rig.settle();
    REQUIRE(rig.surface().cursor().keyed);
    rig.harness().click(*mov::test::item_in(
        *rig.harness().window().contentItem(), "closeButton"));
    REQUIRE(mov::test::wait_until_closed(rig.dialog()));
    rig.open();
    CHECK_FALSE(rig.surface().cursor().shown);
  }
  SECTION("the pointer's in the expanded chart") {
    rig.open();
    hover(rig, 0.5);
    REQUIRE(rig.surface().cursor().shown);
    shut(rig);
    rig.harness().hover(QPointF{5.0, 5.0});
    rig.open();
    CHECK_FALSE(rig.surface().cursor().shown);
    CHECK(rig.all("timeFlag").isEmpty());
  }
  SECTION("the keyboard's in the panel") {
    rig.panel().forceActiveFocus(Qt::TabFocusReason);
    rig.harness().press_key(Qt::Key_Right);
    static_cast<void>(rig.turn());
    REQUIRE(rig.chart().panel()->cursor().keyed);
    rig.harness().press_key(Qt::Key_Return);
    REQUIRE(mov::test::wait_until_opened(rig.dialog()));
    rig.settle();
    CHECK_FALSE(rig.surface().cursor().shown);
    shut(rig);
    static_cast<void>(rig.turn());
    CHECK_FALSE(rig.chart().panel()->cursor().shown);
  }
}

TEST_CASE("Opened again the chart is whole, and closed it leaves nothing",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  REQUIRE(rig.harness().show());
  rig.open();
  shut(rig);
  CHECK(mov::test::find_visual_child(*rig.harness().window().contentItem(),
                                     "expandedChartView") == nullptr);
  rig.open();
  CHECK(rig.view().property("settled").toBool());
  CHECK(rig.all("lines").size() == 2);
  CHECK(item_named(rig.harness(), "overviewLines")
            ->property("drawnLines")
            .toInt() == 2);
  CHECK(item_named(rig.harness(), "overviewBrush")->opacity() == 1.0);
}

TEST_CASE("Without its opener the focus goes to the fallback",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  REQUIRE(rig.harness().show());
  QQuickItem& opener = *item_named(rig.harness(), "opener");
  mov::test::open_from_keyboard(rig.harness(), opener, rig.dialog());
  const bool hidden = GENERATE(true, false);
  CAPTURE(hidden);
  if (hidden) {
    opener.setVisible(false);
  } else {
    opener.setEnabled(false);
  }
  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(mov::test::wait_until_closed(rig.dialog()));
  CHECK(item_named(rig.harness(), "fallback")->hasActiveFocus());
}

TEST_CASE("A screen reader hears the chart and its boxes, not the brush",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  REQUIRE(rig.harness().show());
  rig.open();
  hover(rig, 0.25);
  const QString tree = rig.harness().accessibility_tree();
  CAPTURE(tree.toStdString());
  CHECK(
      tree.contains(QStringLiteral("Chart \"Water level chart, Pensacola\"")));
  CHECK(tree.contains(QStringLiteral("CheckBox \"Residual\"")));
  // The value is the box's description and nothing of its own, nor are the
  // overview's dates.
  CHECK_FALSE(tree.contains(QStringLiteral("StaticText \"0.270 m\"")));
  CHECK_FALSE(tree.contains(QStringLiteral("Dec 20")));
  CHECK(mov::test::accessible_description(*item_named(
            rig.harness(), "legendSeries0")) == QStringLiteral("0.270 m"));
}

TEST_CASE("A paused chart lets no hand and no key move the window",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  REQUIRE(rig.harness().show());
  rig.chart().zoomAt(0.5, 0.5);
  const core::TimeRange before = window_of(rig);
  const QPointF on = rig.panel().mapToScene(QPointF{250.0, 60.0});
  const auto try_all = [&] {
    rig.panel().forceActiveFocus(Qt::TabFocusReason);
    rig.harness().press_key(Qt::Key_PageDown);
    rig.harness().pointer().drag(on, QPointF{-80.0, 0.0});
  };
  REQUIRE(rig.panel().setProperty("paused", true));
  try_all();
  CHECK(window_of(rig) == before);
  REQUIRE(rig.panel().setProperty("paused", false));
  try_all();
  CHECK_FALSE(window_of(rig) == before);
}

TEST_CASE("Opening stops what the panel's chart had under way",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  const QObject* const motion = rig.panel().findChild<QObject*>("chartMotion");
  REQUIRE(motion != nullptr);
  rig.harness().pointer().wheel(rig.panel().mapToScene(QPointF{250.0, 60.0}),
                                120, Qt::ControlModifier);
  REQUIRE(motion->property("moving").toBool());
  mov::test::open_popup(rig.dialog());
  CHECK_FALSE(motion->property("moving").toBool());
  const core::TimeRange there = window_of(rig);
  rig.settle();
  CHECK(window_of(rig) == there);
}

// ---- The panes ----

TEST_CASE("The panes share the height, the first one two parts of it",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  rig.open();
  // Every pane has its title.
  CHECK(rig.all("paneTitle").size() == 2);
  const double first = rig.plot(0).height();
  const double second = rig.plot(1).height();
  CHECK_THAT(first, WithinAbs(2.0 * second, 2.0));
  // The chart fills the room over the overview: nothing scrolls.
  CHECK_FALSE(panes_of(rig).possible());
  const QRectF axis =
      ExpandedRig::in_window(*mov::test::item_in(rig.view(), "timeAxis"));
  CHECK(rig.strip().top() - axis.bottom() == 12.0);

  // One alone has all of it, none leaves the axis where it is.
  rig.chart().setVisible(chart::gauge::residual, false);
  rig.settle();
  CHECK(rig.plot(0).height() == first + second + 34.0);
  rig.chart().setVisible(chart::gauge::observed, false);
  rig.chart().setVisible(chart::gauge::predicted, false);
  rig.settle();
  CHECK(rig.all("chartNothingShown").size() == 1);
  CHECK(ExpandedRig::in_window(*mov::test::item_in(rig.view(), "timeAxis")) ==
        axis);
}

TEST_CASE("One station's chart has no layout to choose",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  rig.open();
  CHECK_FALSE(item_named(rig.harness(), "layoutControl")->isVisible());
}

TEST_CASE("Compared stations are laid over each other or stacked",
          "[ui][expanded_chart]") {
  ExpandedRig rig{mov::test::expanded_chart::compared_gauges(3)};
  rig.dialog().setProperty("comparing", true);
  rig.open();
  QQuickItem& layout = *item_named(rig.harness(), "layoutControl");
  const auto choose = [&](int index) {
    rig.harness().click(*mov::test::container_items(layout).at(index));
    rig.settle();
  };
  REQUIRE(layout.isVisible());
  CHECK(layout.property("currentIndex").toInt() == 0);
  REQUIRE(rig.all("lines").size() == 1);  // they share an axis
  const auto pane_names = [&rig] {
    QStringList names;
    for (QQuickItem* const title : rig.all("paneTitle")) {
      QAccessibleInterface* const node =
          QAccessible::queryAccessibleInterface(title);
      REQUIRE(node != nullptr);
      names << node->text(QAccessible::Name);
    }
    return names;
  };
  CHECK(pane_names() ==
        QStringList{QStringLiteral("Water level, m above MLLW")});
  // The letters at the lines' ends, as in the card, inside the view.
  const auto letters_shown = [&rig] {
    return std::ranges::count_if(
        rig.all("endLetter"), [&rig](const QQuickItem* letter) {
          return letter->isVisible() and
                 rig.place(*letter).right() <= rig.view().width();
        });
  };
  CHECK(letters_shown() == 3);
  choose(1);
  CHECK(rig.chart().expanded()->stacked());
  REQUIRE(rig.all("lines").size() == 3);
  CHECK(pane_names() ==
        QStringList{QStringLiteral("A · Gauge A, m above MLLW"),
                    QStringLiteral("B · Gauge B, m above MLLW"),
                    QStringLiteral("C · Gauge C, m above MLLW")});
  CHECK(letters_shown() == 3);
  // Whole pixels, so the first may have two more.
  for (const int row : {1, 2}) {
    CHECK_THAT(rig.plot(0).height(), WithinAbs(rig.plot(row).height(), 2.0));
  }
  CHECK_FALSE(panes_of(rig).possible());

  // The choice outlives the dialog.
  shut(rig);
  rig.open();
  CHECK(layout.property("currentIndex").toInt() == 1);
  CHECK(rig.all("lines").size() == 3);
  choose(0);
  CHECK_FALSE(rig.chart().expanded()->stacked());
  CHECK(rig.all("lines").size() == 1);
}

TEST_CASE("A stacked pane's title cuts the station's name, not its unit",
          "[ui][expanded_chart]") {
  auto member = chart::chart_series(
      chart::gauge_specs()[chart::gauge::observed], chart::station("8729840"));
  member.color = mov::test::must(mov::view::CompareSlot::make(0));
  member.label = QString(500, u'b');
  ExpandedRig rig{chart::content_of({std::move(member)})};
  rig.chart().expanded()->setStacked(true);
  rig.open();
  const QList<QQuickItem*> texts =
      mov::test::item_in(rig.pane(0), "paneTitle")->childItems();
  REQUIRE(texts.size() == 2);
  CHECK(texts[0]->property("text").toString().startsWith(
      QStringLiteral("A · bbb")));
  CHECK(texts[0]->property("truncated").toBool());
  CHECK(texts[1]->property("text").toString() ==
        QStringLiteral("m above MLLW"));
  CHECK_FALSE(texts[1]->property("truncated").toBool());
  CHECK(rig.place(*texts[1]).right() <= rig.view().width());
}

TEST_CASE("Of three panes the first has what the others' least leaves",
          "[ui][expanded_chart]") {
  ExpandedRig rig{three_axes()};
  rig.open();
  REQUIRE(rig.all("lines").size() == 3);
  CHECK(rig.plot(1).height() == 120.0);
  CHECK(rig.plot(2).height() == 120.0);
  CHECK(rig.plot(0).height() > 150.0);
  CHECK_FALSE(panes_of(rig).possible());
}

TEST_CASE("Panes that do not fit scroll over a time axis that stays",
          "[ui][expanded_chart]") {
  // Three panes in the least window, or four in the usual one.
  const bool least = GENERATE(true, false);
  CAPTURE(least);
  ExpandedRig rig{least ? three_axes() : four_axes(), chart::t0 + 73h,
                  least ? Window::least : Window::usual};
  REQUIRE(rig.harness().show());
  rig.open();
  for (const int row : {0, 1, 2}) {
    CHECK(rig.plot(row).height() == 120.0);
  }
  rig.chart().zoomAt(0.5, 0.5);
  hover(rig, 0.5);
  const auto axis = [&rig] {
    return rig.place(*mov::test::item_in(rig.view(), "timeAxis"));
  };
  const auto pill = [&rig] { return rig.place(*rig.all("zoomPill").front()); };
  const QRectF axis_before = axis();
  const QRectF pill_before = pill();
  CHECK(axis_before.bottom() == rig.view().height());
  CHECK(pill_before.top() == 4.0);
  const Scrolling panes = panes_of(rig);
  REQUIRE(panes.possible());
  CHECK(panes.item->clip());
  CHECK(panes.at() == 0.0);
  CHECK(rig.all("panesScrollIndicator").size() == 1);

  // With the keys, to the end and no further.
  rig.harness().press_key(Qt::Key_Down);
  CHECK(panes.at() == std::min(120.0, panes.most()));
  for (int i = 0; i < 5; ++i) {
    rig.harness().press_key(Qt::Key_Down);
  }
  CHECK(panes.at() == panes.most());
  // The last pane is all there, its lowest label too.
  const QRectF last = rig.plot(least ? 2 : 3);
  CHECK(last.bottom() + 7.0 <= axis().top());
  CHECK(axis() == axis_before);
  CHECK(pill() == pill_before);
  CHECK(rig.all("timeFlag").size() == 1);
  // The overview stays under them.
  CHECK(rig.strip().top() == rig.view().mapRectToScene(axis()).bottom() + 12.0);
  for (int i = 0; i < 6; ++i) {
    rig.harness().press_key(Qt::Key_Up);
  }
  CHECK(panes.at() == 0.0);
}

TEST_CASE("A hand scrolls the panes, up and down over the plots",
          "[ui][expanded_chart]") {
  ExpandedRig rig{three_axes(), chart::t0 + 73h, Window::least};
  REQUIRE(rig.harness().show());
  rig.open();
  const core::TimeRange before = window_of(rig);
  const QPointF from = rig.view().mapToScene(rig.plot(1).center());
  rig.harness().pointer().hold_after_drag(from, QPointF{0.0, -60.0});
  CHECK(panes_of(rig).at() > 20.0);
  rig.harness().pointer().release(from + QPointF{0.0, -60.0});
  CHECK(window_of(rig) == before);
}

TEST_CASE("Panes that go leave none scrolled out of sight",
          "[ui][expanded_chart]") {
  ExpandedRig rig{three_axes(), chart::t0 + 73h, Window::least};
  REQUIRE(rig.harness().show());
  rig.open();
  for (int i = 0; i < 5; ++i) {
    rig.harness().press_key(Qt::Key_Down);
  }
  const Scrolling panes = panes_of(rig);
  REQUIRE(panes.at() > 0.0);
  rig.chart().setVisible(chart::gauge::residual, false);
  rig.settle();
  CHECK(panes.at() <= panes.most());
  rig.chart().setVisible(3, false);
  rig.settle();
  CHECK_FALSE(panes.possible());
  CHECK(panes.at() == 0.0);
  // Its key is another's then.
  rig.harness().press_key(Qt::Key_Down);
  CHECK(panes.at() == 0.0);
}

TEST_CASE("The wheel zooms in the expanded chart, with Ctrl or without",
          "[ui][expanded_chart]") {
  const auto modifiers = GENERATE(Qt::KeyboardModifiers{Qt::NoModifier},
                                  Qt::KeyboardModifiers{Qt::ControlModifier});
  ExpandedRig rig{whole_gauge()};
  rig.open();
  hover(rig, 0.5);
  const auto length = [&rig] {
    return window_of(rig).end() - window_of(rig).begin();
  };
  const auto before = length();
  const QObject* const motion = rig.view().findChild<QObject*>("chartMotion");
  REQUIRE(motion != nullptr);
  rig.harness().pointer().wheel(rig.view().mapToScene(rig.plot(0).center()),
                                120, modifiers);
  REQUIRE(mov::test::drive_until(
      [&] { return not motion->property("moving").toBool(); }, 5s));
  CHECK(length() < before);
}

// ---- Where the pill, Now and the crosshair's time stand ----

TEST_CASE("Zoomed, the pill is in the title row and Now stays in the plot",
          "[ui][expanded_chart]") {
  // Now at the middle of six days.
  ExpandedRig rig{
      chart::content_from(chart::gauge_specs(),
                          chart::range(chart::t0, chart::t0 + 144h)),
      chart::t0 + 72h};
  rig.open();
  CHECK(rig.all("nowLabel").size() == 1);
  rig.chart().zoomAt(0.5, 0.5);
  rig.settle();
  CHECK(rig.all("nowLabel").size() == 1);
  CHECK(rig.all("nowAxisLabel").isEmpty());

  const auto pills = rig.all("zoomPill");
  REQUIRE(pills.size() == 1);
  const QRectF pill = rig.place(*pills.front());
  CHECK(pill.right() == rig.plot(0).right());
  CHECK(pill.top() == 4.0);
  CHECK(pill.bottom() == rig.plot(0).top() - 4.0);
}

TEST_CASE("A long title ends before the pill", "[ui][expanded_chart]") {
  auto specs = chart::gauge_specs();
  specs.resize(1);
  specs[0].role = mov::view::SeriesRole::other;
  specs[0].quantity = mov::test::must(
      core::GenericQuantity::parse({.token = "a_column", .standard_name = ""}));
  specs[0].label = "The name of a file's column " + std::string(300, 'x');
  ExpandedRig rig{chart::content_from(specs)};
  rig.open();
  const auto title = [&rig] {
    return rig.place(*rig.all("paneTitle").front());
  };
  CHECK_THAT(title().right(), WithinAbs(rig.view().width(), 1.0));
  rig.chart().zoomAt(0.5, 0.5);
  rig.settle();
  CHECK_THAT(
      title().right(),
      WithinAbs(rig.place(*rig.all("zoomPill").front()).left() - 12.0, 1.0));
}

TEST_CASE("A flag on the axis has the crosshair's time, and its place",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  rig.open();
  CHECK(rig.all("timeFlag").isEmpty());
  const QStringList labels = texts(rig.all("timeLabel"));
  const QRectF plot = rig.plot(0);
  bool hid = false;
  for (int i = 0; i <= 40; ++i) {
    const double across = 0.001 + (0.0249 * i);
    hover(rig, across);
    CHECK(rig.all("readoutCard").isEmpty());
    const auto flags = rig.all("timeFlag");
    REQUIRE(flags.size() == 1);
    const QRectF flag = rig.place(*flags.front());
    CAPTURE(across, flag.left(), flag.right());
    const double half = flag.width() / 2.0;
    CHECK_THAT(flag.center().x(),
               WithinAbs(std::clamp(plot.left() + rig.surface().cursor().x,
                                    plot.left() + half, plot.right() - half),
                         1.0));
    // No label under it, and no other one is gone.
    const auto left = rig.all("timeLabel");
    for (const QQuickItem* const label : left) {
      const QRectF at = rig.place(*label);
      CHECK(
          (at.right() <= flag.left() - 3.0 or at.left() >= flag.right() + 3.0));
    }
    CHECK(left.size() >= labels.size() - 3);
    hid = hid or left.size() < labels.size();
  }
  CHECK(hid);
  hover(rig, 0.25);
  CHECK(texts(rig.all("timeFlagText")) ==
        QStringList{QStringLiteral("Dec 19, 18:00 CST")});
  rig.surface().clearHover();
  rig.settle();
  CHECK(texts(rig.all("timeLabel")) == labels);
}

// ---- The legend ----

TEST_CASE("The legend has every series and its value at the crosshair",
          "[ui][expanded_chart]") {
  auto specs = chart::gauge_specs();
  // Missing from 36 hours on.
  specs[chart::gauge::predicted].sample = [](std::size_t i) {
    return core::finite_or_missing(i < 360 ? 0.176 : chart::missing);
  };
  ExpandedRig rig{chart::content_from(specs)};
  rig.open();
  const auto values = [&rig] { return texts(rig.shown("legendValue")); };
  CHECK(values() == QStringList{"", "", ""});
  CHECK(texts(rig.shown("legendTime")) == QStringList{""});
  const auto box = [&rig] {
    return ExpandedRig::in_window(*item_named(rig.harness(), "legendSeries0"));
  };
  const QRectF before = box();

  hover(rig, 0.25);
  CHECK(texts(rig.shown("legendTime")) ==
        QStringList{QStringLiteral("at Dec 19, 18:00 CST")});
  CHECK(values() == QStringList{"0.270 m", "0.176 m", ""});
  CHECK(box() == before);
  const auto color = [&rig](int row) {
    return rig.shown("legendValue").at(row)->property("color").value<QColor>();
  };
  CHECK(color(1) == mov::test::token_color(rig.harness(), "textPrimary"));
  // Missing is no value, and does not look like one.
  hover(rig, 0.75);
  CHECK(values().at(1) == QStringLiteral("Missing"));
  CHECK(color(0) == mov::test::token_color(rig.harness(), "textPrimary"));
  CHECK(color(1) == mov::test::token_color(rig.harness(), "textSecondary"));
}

TEST_CASE("The legend marks each series as its line is drawn",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  rig.open();
  const auto bars = [&rig](const char* row) {
    return ChartViewRig::all(*item_named(rig.harness(), row), "swatchBar");
  };
  const auto color = [&](const char* row) {
    return bars(row).front()->property("color").value<QColor>();
  };
  CHECK(bars("legendSeries0").size() == 1);
  CHECK(bars("legendSeries1").size() == 2);  // dashed
  CHECK(bars("legendSeries2").size() == 1);
  CHECK(color("legendSeries0") ==
        mov::test::token_color(rig.harness(), "observed"));
  CHECK(color("legendSeries1") ==
        mov::test::token_color(rig.harness(), "predicted"));
  CHECK(color("legendSeries2") ==
        mov::test::token_color(rig.harness(), "residual"));
}

TEST_CASE("A box of the legend shows its series, and follows the chart",
          "[ui][expanded_chart]") {
  ExpandedRig rig{chart::content_from(chart::gauge_specs())};
  REQUIRE(rig.harness().show());
  rig.open();
  const QQuickItem& residual = *item_named(rig.harness(), "legendSeries2");
  CHECK_FALSE(residual.property("checked").toBool());
  rig.harness().click(residual);
  rig.settle();
  CHECK(residual.property("checked").toBool());
  CHECK(rig.chart().visibility() == std::vector<bool>{true, true, true});
  CHECK(rig.all("lines").size() == 2);
  // Whoever else hides it.
  rig.chart().setVisible(chart::gauge::residual, false);
  rig.settle();
  CHECK_FALSE(residual.property("checked").toBool());
}

TEST_CASE("The hint names the keys that scroll where the panes do",
          "[ui][expanded_chart]") {
  const auto hint = [](ExpandedRig& rig) {
    return texts(rig.shown("legendHint")).front();
  };
  ExpandedRig usual{three_axes()};
  usual.open();
  CHECK_FALSE(hint(usual).contains(QStringLiteral("↑ ↓")));
  ExpandedRig least{three_axes(), chart::t0 + 73h, Window::least};
  least.open();
  CHECK(hint(least).contains(QStringLiteral("↑ ↓ scroll")));
}

TEST_CASE("A legend longer than its column scrolls to the box in focus",
          "[ui][expanded_chart]") {
  std::vector<chart::SeriesSpec> specs;
  for (std::size_t i = 0; i < 20; ++i) {
    auto spec = chart::gauge_specs()[0];
    spec.role = mov::view::SeriesRole::other;
    spec.other_index = i;
    specs.push_back(spec);
  }
  ExpandedRig rig{all_shown(specs), chart::t0 + 73h, Window::least};
  REQUIRE(rig.harness().show());
  rig.open();
  const QQuickItem& scroller = *item_named(rig.harness(), "legendScroller");
  REQUIRE(scroller.property("interactive").toBool());
  const auto inside = [&](const char* name) {
    const QRectF at = ExpandedRig::in_window(*item_named(rig.harness(), name));
    const QRectF room = ExpandedRig::in_window(scroller);
    return at.top() >= room.top() and at.bottom() <= room.bottom();
  };
  CHECK_FALSE(inside("legendSeries19"));
  item_named(rig.harness(), "legendSeries19")
      ->forceActiveFocus(Qt::TabFocusReason);
  CHECK(inside("legendSeries19"));
  item_named(rig.harness(), "legendSeries0")
      ->forceActiveFocus(Qt::TabFocusReason);
  CHECK(inside("legendSeries0"));
}

TEST_CASE("Tab goes from the chart to the header, then to the boxes",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  REQUIRE(rig.harness().show());
  rig.open();
  REQUIRE(rig.view().hasActiveFocus());
  const auto focused = [&rig] {
    const QQuickItem* const item = rig.harness().window().activeFocusItem();
    return item->inherits("QQuickTabButton") ? text_of(*item)
                                             : item->objectName();
  };
  QStringList order;
  for (int i = 0; i < 6; ++i) {
    mov::test::tab(rig.harness());
    order << focused();
  }
  CHECK(order == QStringList{"Chart", "closeButton", "legendSeries0",
                             "legendSeries1", "legendSeries2",
                             "expandedChartView"});
}

// ---- The overview ----

TEST_CASE("The overview stands under the plots, with its dates and the window",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  rig.open();
  const QRectF plot = rig.view().mapRectToScene(rig.plot(0));
  CHECK(rig.strip().left() == plot.left());
  CHECK(rig.strip().right() == plot.right());
  CHECK(rig.strip().height() == 64.0);
  CHECK(item_named(rig.harness(), "overviewLines")
            ->property("drawnLines")
            .toInt() == 2);
  CHECK(texts(rig.shown("overviewDate")) ==
        QStringList{"Dec 19", "Dec 20", "Dec 21", "Dec 22"});
  const auto dates = rig.shown("overviewDate");
  for (int day = 0; day < 4; ++day) {
    CHECK_THAT(ExpandedRig::in_window(*dates.at(day)).center().x(),
               WithinAbs(rig.on_strip(day / 3.0).x(), 1.0));
  }

  // The band is all of it, then what is shown.
  CHECK(rig.band() == rig.strip());
  rig.chart().zoomAt(0.5, 0.5);
  rig.settle();
  CHECK_THAT(rig.band().left(), WithinAbs(rig.on_strip(0.25).x(), 0.5));
  CHECK_THAT(rig.band().right(), WithinAbs(rig.on_strip(0.75).x(), 0.5));
}

TEST_CASE("Dashes show in the panes and in the overview at each one's scale",
          "[ui][expanded_chart]") {
  // 40 days are too many for dashes in either, 20 are not.
  ExpandedRig rig{chart::content_from({chart::hourly_tide(40)})};
  rig.open();
  const auto dashed = [&rig] {
    return mov::test::must(rig.surface().drawing()).series.front().pattern ==
           mov::view::LinePattern::short_dashes;
  };
  const auto overview_dashed = [&rig] {
    return rig.surface().overview_drawing().series.front().pattern ==
           mov::view::LinePattern::short_dashes;
  };
  const auto legend_dashed = [&rig] {
    return item_named(rig.harness(), "legendSeries0")
               ->property("linePattern")
               .toInt() ==
           static_cast<int>(mov::view::LinePattern::short_dashes);
  };
  CHECK_FALSE(dashed());
  CHECK_FALSE(overview_dashed());
  CHECK(legend_dashed());
  rig.chart().zoomAt(0.5, 0.5);
  rig.settle();
  CHECK(dashed());
  CHECK_FALSE(overview_dashed());
  CHECK(legend_dashed());
}

TEST_CASE("The band pans, and nothing of the overview is drawn again",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  rig.open();
  rig.chart().zoomAt(0.0, 0.25);  // the first 18 hours
  rig.settle();
  static_cast<void>(rig.surface().take_costs());

  drag_brush(rig, 0.1, 0.5);
  CHECK(near(window_of(rig).begin(), chart::t0 + 36h));
  CHECK(near(window_of(rig).end(), chart::t0 + 54h));
  CHECK(rig.surface().take_costs().overviews == 0);
}

TEST_CASE("Past the range's end the band waits for the hand to come back",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  rig.open();
  rig.chart().zoomAt(0.0, 0.25);
  rig.settle();
  mov::test::Pointer& hand = rig.harness().pointer();
  hand.press(rig.on_strip(0.1));
  hand.drag_to(rig.on_strip(1.5));
  rig.settle();
  CHECK(window_of(rig).end() == span_end(rig));
  hand.drag_to(rig.on_strip(0.2));
  hand.release(rig.on_strip(0.2));
  rig.settle();
  CHECK(near(window_of(rig).begin(), chart::t0 + 7h + 12min));
}

TEST_CASE("A handle moves its end of the window", "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  rig.open();
  // From the whole range: the handles are at its ends.
  drag_brush(rig, 0.0, 0.25);
  CHECK(near(window_of(rig).begin(), chart::t0 + 18h));
  CHECK(window_of(rig).end() == span_end(rig));
  drag_brush(rig, 1.0, -0.25);
  CHECK(near(window_of(rig).begin(), chart::t0 + 18h));
  CHECK(near(window_of(rig).end(), chart::t0 + 54h));
  // Past the other one it stops at the least window, an hour.
  drag_brush(rig, 0.75, -0.7);
  CHECK(near(window_of(rig).begin(), chart::t0 + 18h));
  CHECK(window_of(rig).end() - window_of(rig).begin() == 1h);
  // Back out to all of it.
  drag_brush(rig, 0.25 + (1.0 / 72.0) + 0.008, 0.9);
  CHECK(window_of(rig).end() == span_end(rig));
}

TEST_CASE("A press beside the band brings the window there",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  rig.open();
  rig.chart().zoomAt(0.0, 0.25);
  rig.settle();
  mov::test::Pointer& hand = rig.harness().pointer();
  hand.press(rig.on_strip(0.5));
  rig.settle();
  CHECK(near(window_of(rig).begin(), chart::t0 + 27h));
  CHECK(near(window_of(rig).end(), chart::t0 + 45h));
  // Held on to, it goes along.
  hand.drag_to(rig.on_strip(0.6));
  hand.release(rig.on_strip(0.6));
  rig.settle();
  CHECK(near(window_of(rig).begin(), chart::t0 + 34h + 12min));
}

TEST_CASE("The brush ends a glide and gives the chart the focus",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  REQUIRE(rig.harness().show());
  rig.open();
  item_named(rig.harness(), "legendSeries0")
      ->forceActiveFocus(Qt::TabFocusReason);
  rig.harness().pointer().wheel(rig.view().mapToScene(rig.plot(0).center()),
                                120);
  const QObject* const motion = rig.view().findChild<QObject*>("chartMotion");
  REQUIRE(motion->property("moving").toBool());
  rig.harness().click(rig.on_strip(0.5));
  CHECK_FALSE(motion->property("moving").toBool());
  CHECK(rig.view().hasActiveFocus());
  CHECK_FALSE(mov::test::focus_ring_shown(rig.view()));
}

TEST_CASE("A press left of the band brings the window there too",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  rig.open();
  rig.chart().zoomAt(1.0, 0.25);
  rig.settle();
  rig.harness().click(rig.on_strip(0.5));
  rig.settle();
  CHECK(near(window_of(rig).begin(), chart::t0 + 27h));
}

TEST_CASE("A handle stays where in it the hand took hold",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  rig.open();
  rig.chart().zoomAt(0.5, 0.5);
  rig.settle();
  mov::test::Pointer& hand = rig.harness().pointer();
  const core::TimeRange before = window_of(rig);
  for (const double off : {-8.0, 8.0}) {
    CAPTURE(off);
    const QPointF start = rig.on_strip(0.25) + QPointF{off, 0.0};
    hand.press(start);
    hand.drag_to(start + QPointF{1.0, 0.0});
    rig.settle();
    CHECK(near(window_of(rig).begin(), before.begin()));
    hand.drag_to(start);
    hand.release(start);
    rig.settle();
  }
}

TEST_CASE("At the range's ends a handle is held from outside the strip too",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  rig.open();
  const double quarter = rig.strip().width() / 4.0;
  mov::test::Pointer& hand = rig.harness().pointer();
  hand.drag(rig.on_strip(0.0) - QPointF{10.0, 0.0}, QPointF{quarter, 0.0});
  rig.settle();
  CHECK(near(window_of(rig).begin(), chart::t0 + 18h));
  hand.drag(rig.on_strip(1.0) + QPointF{10.0, 0.0}, QPointF{-quarter, 0.0});
  rig.settle();
  CHECK(near(window_of(rig).end(), chart::t0 + 54h));
}

TEST_CASE("The handles leave a short band its middle to pan by",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  rig.open();
  rig.chart().zoomAt(0.5, 2.0 / 72.0);  // some 24 px
  rig.settle();
  const core::TimeRange before = window_of(rig);
  const QRectF band = rig.band();
  REQUIRE(band.width() > 20.0);
  REQUIRE(band.width() < 30.0);
  const QPointF inside{band.left() + (0.4 * band.width()), band.center().y()};
  rig.harness().pointer().drag(inside, QPointF{rig.strip().width() / 6.0, 0.0});
  rig.settle();
  CHECK(near(window_of(rig).begin(), before.begin() + 12h));
  CHECK(near(window_of(rig).end(), before.end() + 12h));
}

TEST_CASE("A band of less than a pixel is seen between two whole handles",
          "[ui][expanded_chart]") {
  // An hour of 40 days.
  auto specs = chart::gauge_specs();
  specs.resize(1);
  specs.front().count = std::size_t{40} * 240;
  specs.front().sample = [](std::size_t) {
    return core::finite_or_missing(0.5);
  };
  ExpandedRig rig{chart::content_from(specs)};
  rig.open();
  rig.chart().zoomAt(0.5, 0.0001);
  rig.settle();
  const auto handle = [&rig](const char* name) {
    return ExpandedRig::in_window(*item_named(rig.harness(), name));
  };
  CHECK(rig.band().width() == 4.0);
  CHECK(handle("brushStart").width() == 8.0);
  CHECK(handle("brushEnd").left() - handle("brushStart").right() == 2.0);
  // Pressed beside them it comes, and holds on.
  const auto length = window_of(rig).end() - window_of(rig).begin();
  const QPointF beside = rig.band().center() + QPointF{40.0, 0.0};
  rig.harness().pointer().drag(beside, QPointF{100.0, 0.0});
  rig.settle();
  CHECK(window_of(rig).end() - window_of(rig).begin() == length);
  CHECK_THAT(rig.band().center().x(), WithinAbs(beside.x() + 100.0, 2.0));
}

TEST_CASE("The cursor says what a press on the overview would take",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  rig.open();
  rig.chart().zoomAt(0.5, 0.5);
  rig.settle();
  const QQuickItem& hand = *item_named(rig.harness(), "brushHand");
  const auto cursor_at = [&](double across) {
    rig.harness().hover(rig.on_strip(across));
    return hand.property("cursorShape").value<Qt::CursorShape>();
  };
  CHECK(cursor_at(0.25) == Qt::SizeHorCursor);
  CHECK(cursor_at(0.5) == Qt::ArrowCursor);
  CHECK(cursor_at(0.75) == Qt::SizeHorCursor);
  CHECK(cursor_at(0.9) == Qt::ArrowCursor);
}

TEST_CASE("A finger takes hold of the overview where it touches",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  REQUIRE(rig.harness().show());
  rig.open();
  rig.chart().zoomAt(0.5, 0.25);  // 27 h to 45 h
  rig.settle();
  mov::test::Pointer& hand = rig.harness().pointer();
  const auto finger = [&hand](QPointF at, QEventPoint::State state) {
    hand.touch({{.id = 1, .at = at, .state = state}});
  };
  const auto tap = [&](double across) {
    finger(rig.on_strip(across), QEventPoint::Pressed);
    finger(rig.on_strip(across), QEventPoint::Released);
    rig.settle();
  };
  const core::TimeRange before = window_of(rig);
  SECTION("a tap on the band leaves it") {
    tap(0.5);
    CHECK(window_of(rig) == before);
  }
  SECTION("a tap beside it brings it, and the next one too") {
    tap(0.8);
    CHECK(near(window_of(rig).begin(), chart::t0 + 48h + 36min));
    tap(0.3);
    CHECK(near(window_of(rig).begin(), chart::t0 + 12h + 36min));
  }
  SECTION("a handle") {
    const QPointF from = rig.on_strip(0.625);
    const QPointF by{rig.strip().width() / 4.0, 0.0};
    finger(from, QEventPoint::Pressed);
    for (int i = 1; i <= 5; ++i) {
      finger(from + (by * i / 5.0), QEventPoint::Updated);
    }
    finger(from + by, QEventPoint::Released);
    rig.settle();
    CHECK(near(window_of(rig).begin(), before.begin()));
    CHECK(near(window_of(rig).end(), before.end() + 18h));
  }
}

TEST_CASE("The window may change under a hand on the overview",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  REQUIRE(rig.harness().show());
  rig.open();
  rig.chart().zoomAt(0.0, 0.25);
  rig.settle();
  mov::test::Pointer& hand = rig.harness().pointer();
  hand.press(rig.on_strip(0.1));
  SECTION("reset") {
    hand.drag_to(rig.on_strip(0.3));
    rig.harness().press_key(Qt::Key_0);
    rig.settle();
    hand.drag_to(rig.on_strip(0.31));
    rig.settle();
    CHECK(rig.surface().window().at_full_span);
    hand.release(rig.on_strip(0.31));
  }
  SECTION("closed") {
    const QPointF to = rig.on_strip(0.3);
    const core::TimeRange before = window_of(rig);
    shut(rig);
    hand.drag_to(to);
    hand.release(to);
    CHECK(window_of(rig) == before);
  }
}
