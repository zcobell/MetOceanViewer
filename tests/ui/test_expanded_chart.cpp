// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The expanded chart (docs/chart-design.md §7.2) over a real Chart: the panes'
// shares, the legend, the time flag, the pill's place, the overview brush, and
// how it opens and closes. The shell's part, the Expand button and Enter, is in
// test_shell.cpp.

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
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <cstddef>
#include <string>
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
  SECTION("the pointer's does not count") {
    hover(rig, 0.5);
    REQUIRE(rig.surface().cursor().shown);
    escape();
    CHECK(mov::test::wait_until_closed(rig.dialog()));
  }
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
  const QQuickItem& scroller = *item_named(rig.harness(), "expandedScroller");
  CHECK_FALSE(scroller.property("interactive").toBool());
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

TEST_CASE("Of three panes the first has what the others' least leaves",
          "[ui][expanded_chart]") {
  ExpandedRig rig{three_axes()};
  rig.open();
  REQUIRE(rig.all("lines").size() == 3);
  CHECK(rig.plot(1).height() == 120.0);
  CHECK(rig.plot(2).height() == 120.0);
  CHECK(rig.plot(0).height() > 150.0);
  CHECK_FALSE(item_named(rig.harness(), "expandedScroller")
                  ->property("interactive")
                  .toBool());
}

TEST_CASE("In the least window no pane is under 120 px, and they scroll",
          "[ui][expanded_chart]") {
  ExpandedRig rig{three_axes(), chart::t0 + 73h, Window::least};
  REQUIRE(rig.harness().show());
  rig.open();
  for (const int row : {0, 1, 2}) {
    CHECK(rig.plot(row).height() == 120.0);
  }
  const QQuickItem& scroller = *item_named(rig.harness(), "expandedScroller");
  const auto scrolled = [&scroller] {
    return scroller.property("contentY").toDouble();
  };
  REQUIRE(scroller.property("interactive").toBool());
  CHECK(scrolled() == 0.0);
  CHECK(rig.shown("expandedScrollIndicator").size() == 1);

  // With the keys the chart leaves, to the end and no further.
  rig.harness().press_key(Qt::Key_Down);
  CHECK(scrolled() == 120.0);
  for (int i = 0; i < 5; ++i) {
    rig.harness().press_key(Qt::Key_Down);
  }
  const double most =
      scroller.property("contentHeight").toDouble() - scroller.height();
  CHECK(scrolled() == most);
  for (int i = 0; i < 6; ++i) {
    rig.harness().press_key(Qt::Key_Up);
  }
  CHECK(scrolled() == 0.0);

  // The overview stays under them.
  CHECK(rig.strip().bottom() < 600.0 - 24.0);
}

TEST_CASE("The wheel alone zooms in the expanded chart",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  rig.open();
  hover(rig, 0.5);
  rig.harness().pointer().wheel(rig.view().mapToScene(rig.plot(0).center()),
                                120);
  const QObject* const motion = rig.view().findChild<QObject*>("chartMotion");
  REQUIRE(motion != nullptr);
  CHECK(motion->property("moving").toBool());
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

TEST_CASE("The legend has every series, its value and its box",
          "[ui][expanded_chart]") {
  ExpandedRig rig{chart::content_from(chart::gauge_specs())};
  REQUIRE(rig.harness().show());
  rig.open();
  const auto values = [&rig] { return texts(rig.shown("legendValue")); };
  CHECK(values() == QStringList{"", "", ""});
  CHECK(texts(rig.shown("legendTime")) == QStringList{""});
  const auto box = [&rig] {
    return ExpandedRig::in_window(*item_named(rig.harness(), "legendSeries0"));
  };
  const QRectF before = box();
  CHECK(rig.harness().accessibility_tree().contains(
      QStringLiteral("CheckBox \"Residual\"\n")));

  hover(rig, 0.25);
  CHECK(texts(rig.shown("legendTime")) ==
        QStringList{QStringLiteral("at Dec 19, 18:00 CST")});
  CHECK(values() == QStringList{"0.270 m", "0.176 m", ""});
  CHECK(box() == before);

  // A box shows its series, in the panel too.
  const QQuickItem& residual = *item_named(rig.harness(), "legendSeries2");
  CHECK_FALSE(residual.property("checked").toBool());
  rig.harness().click(residual);
  rig.settle();
  CHECK(residual.property("checked").toBool());
  CHECK(rig.chart().visibility() == std::vector<bool>{true, true, true});
  CHECK(rig.all("lines").size() == 2);
  // And follows whoever else does.
  rig.chart().setVisible(chart::gauge::residual, false);
  rig.settle();
  CHECK_FALSE(residual.property("checked").toBool());

  // A screen reader hears the value with the name.
  hover(rig, 0.25);
  CHECK(mov::test::accessible_description(*item_named(
            rig.harness(), "legendSeries0")) == QStringLiteral("0.270 m"));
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

TEST_CASE("Tab goes from the chart to Close, then to the boxes",
          "[ui][expanded_chart]") {
  ExpandedRig rig{whole_gauge()};
  REQUIRE(rig.harness().show());
  rig.open();
  REQUIRE(rig.view().hasActiveFocus());
  const auto focused = [&rig] {
    return rig.harness().window().activeFocusItem()->objectName();
  };
  QStringList order;
  for (int i = 0; i < 5; ++i) {
    mov::test::tab(rig.harness());
    order << focused();
  }
  CHECK(order == QStringList{"closeButton", "legendSeries0", "legendSeries1",
                             "legendSeries2", "expandedChartView"});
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
    return mov::test::must(rig.surface().drawing()).series.front().dashed;
  };
  const auto overview_dashed = [&rig] {
    return rig.surface().overview_drawing().series.front().dashed;
  };
  const auto legend_dashed = [&rig] {
    return item_named(rig.harness(), "legendSeries0")
        ->property("predicted")
        .toBool();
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
  rig.chart().setWindowStart(chart::t0.time_since_epoch().count());
  rig.chart().zoomAt(0.0, 0.25);  // the first 18 hours
  rig.settle();
  static_cast<void>(rig.surface().take_costs());

  drag_brush(rig, 0.1, 0.5);
  CHECK(near(window_of(rig).begin(), chart::t0 + 36h));
  CHECK(near(window_of(rig).end(), chart::t0 + 54h));
  // Past the end of the range it stops there, and is under the hand again when
  // that comes back.
  mov::test::Pointer& hand = rig.harness().pointer();
  hand.press(rig.on_strip(0.6));
  hand.drag_to(rig.on_strip(1.5));
  rig.settle();
  CHECK(window_of(rig).end() == span_end(rig));
  hand.drag_to(rig.on_strip(0.2));
  hand.release(rig.on_strip(0.2));
  rig.settle();
  CHECK(near(window_of(rig).begin(), chart::t0 + 7h + 12min));
  CHECK(rig.surface().take_costs().overviews == 0);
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
