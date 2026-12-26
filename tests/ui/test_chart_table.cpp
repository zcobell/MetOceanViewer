// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The expanded chart's table (ChartTable.qml; docs/chart-design.md §7.2): how
// it takes the chart's place, what it shows, its keys and what it reads out.
// Its rows are test_chart_table_model.cpp's.

#include <QLatin1String>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <Qt>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>
#include <utility>
#include <vector>

#include "control_checklist.hpp"
#include "expanded_chart_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/must.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/series_display.hpp"

namespace app = mov::app;
namespace chart = mov::test::chart;
using mov::test::item_named;
using mov::test::chart_view::whole_gauge;
using mov::test::expanded_chart::ExpandedRig;
using namespace std::chrono_literals;

namespace {

/// The expanded chart with its table open.
class TableRig : public ExpandedRig {
 public:
  explicit TableRig(app::ChartContent content = whole_gauge(),
                    mov::test::expanded_chart::Window size =
                        mov::test::expanded_chart::Window::usual)
      : ExpandedRig{std::move(content), chart::t0 + 73h, size} {
    REQUIRE(harness().show());
    open();
    choose("Table");
    merged();
  }

  /// Presses a segment of Chart | Table.
  void choose(const char* label) {
    harness().click(segment(label));
    settle();
  }
  [[nodiscard]] QQuickItem& segment(const char* label) {
    QQuickItem* const bar = item_named(harness(), "chartOrTable");
    for (const int index : {0, 1}) {
      QQuickItem* item = nullptr;
      REQUIRE(QMetaObject::invokeMethod(
          bar, "itemAt", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, index)));
      if (item->property("text").toString() == QLatin1String{label}) {
        return *item;
      }
    }
    FAIL("No segment " << label);
    return *bar;
  }
  /// Waits for `rows` of them, and for the place in them.
  void merged_to(int rows) {
    REQUIRE(mov::test::drive_until([&] { return count() == rows; }, 5s));
    settle();
  }
  /// Waits for rows, and lays them out.
  void merged() {
    REQUIRE(mov::test::drive_until([this] { return count() > 0; }, 5s));
    settle();
  }
  /// Waits for the rows of a narrower window, `most` or fewer.
  void merged(int most) {
    REQUIRE(mov::test::drive_until(
        [&] { return count() > 0 and count() <= most; }, 5s));
    settle();
    static_cast<void>(grab());
  }
  [[nodiscard]] QQuickItem& table() {
    return *item_named(harness(), "chartTable");
  }
  [[nodiscard]] QQuickItem& list() {
    return *item_named(harness(), "tableList");
  }
  [[nodiscard]] int count() { return list().property("count").toInt(); }
  [[nodiscard]] int current() {
    return list().property("currentIndex").toInt();
  }
  /// The first row that shows whole. A list may begin elsewhere than at 0.
  [[nodiscard]] int top() {
    return static_cast<int>((list().property("contentY").toDouble() -
                             list().property("originY").toDouble()) /
                            28.0);
  }
  /// Its time.
  [[nodiscard]] QString top_time() { return row(top()).front(); }
  /// The texts of a row that shows.
  [[nodiscard]] QStringList row(int row) {
    const QQuickItem* const item = item_named(
        harness(),
        QStringLiteral("tableRow%1").arg(row).toLatin1().constData());
    QStringList out{
        mov::test::item_in(*item, "tableTime")->property("text").toString()};
    for (int column = 0;; ++column) {
      const auto cells =
          all(*item,
              QStringLiteral("tableCell%1").arg(column).toLatin1().constData());
      if (cells.isEmpty()) {
        return out;
      }
      out << cells.front()->property("text").toString();
    }
  }
  [[nodiscard]] QStringList heads() {
    QStringList out;
    for (const char* const name : {"columnLabel", "columnUnit"}) {
      for (const QQuickItem* const item : all(table(), name)) {
        out << item->property("text").toString();
      }
    }
    return out;
  }
  [[nodiscard]] QString hint() {
    return shown("legendHint").front()->property("text").toString();
  }
  void press(int key) {
    harness().press_key(static_cast<Qt::Key>(key));
    static_cast<void>(grab());
  }
};

}  // namespace

TEST_CASE("The table takes the chart's place and gives it back",
          "[ui][expanded_chart][chart_table]") {
  TableRig rig;
  const QRectF place = ExpandedRig::in_window(rig.table());
  CHECK(place == ExpandedRig::in_window(rig.view()));
  CHECK(rig.heads() == QStringList{"Observed", "Predicted", "Residual",
                                   "m above MLLW", "m above MLLW", "m"});
  CHECK(rig.count() == 721);
  CHECK(rig.row(0) ==
        QStringList{"Dec 19, 00:00 CST", "0.050", "0.0000", "0.0500"});
  CHECK(rig.view().opacity() == 0.0);
  CHECK_FALSE(rig.view().isEnabled());
  CHECK(rig.hint().startsWith(QStringLiteral("↑ ↓ move")));

  rig.choose("Chart");
  CHECK(rig.shown("chartTable").isEmpty());
  CHECK(rig.view().opacity() == 1.0);
  CHECK(rig.view().isEnabled());
  CHECK(rig.hint().startsWith(QStringLiteral("Drag to pan")));

  // Opened again it is the chart, whatever was left.
  rig.choose("Table");
  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(mov::test::wait_until_closed(rig.dialog()));
  rig.open();
  CHECK(rig.shown("chartTable").isEmpty());
  CHECK(rig.view().hasActiveFocus());
}

TEST_CASE("Compared stations have a column each, under their letters",
          "[ui][expanded_chart][chart_table]") {
  TableRig rig{mov::test::expanded_chart::compared_gauges(3)};
  rig.dialog().setProperty("comparing", true);
  rig.settle();
  CHECK(rig.heads() == QStringList{"Gauge A", "Gauge B", "Gauge C",
                                   "m above MLLW", "m above MLLW",
                                   "m above MLLW"});
  QStringList letters;
  for (const QQuickItem* const disc :
       TableRig::all(rig.table(), "letterDisc")) {
    letters << disc->childItems().front()->property("text").toString();
  }
  CHECK(letters == QStringList{"A", "B", "C"});
  CHECK(rig.row(0).size() == 4);

  // Panes mean nothing to a table; the chart has the layout again.
  const QQuickItem& layout = *item_named(rig.harness(), "layoutControl");
  CHECK_FALSE(layout.isVisible());
  rig.choose("Chart");
  CHECK(layout.isVisible());
}

TEST_CASE("Under the table the legend and the overview go on",
          "[ui][expanded_chart][chart_table]") {
  TableRig rig;
  CHECK(rig.chart().expanded()->active());
  const QRectF strip = rig.strip();

  // The band pans; the table follows it, from its first row.
  rig.chart().zoomAt(0.0, 0.25);  // the first 18 hours
  rig.settle();
  rig.merged(181);
  CHECK(rig.strip() == strip);
  CHECK(rig.band().width() < strip.width() * 0.3);
  rig.harness().pointer().drag(rig.on_strip(0.1),
                               QPointF{strip.width() / 2.0, 0.0});
  rig.settle();
  REQUIRE(mov::test::drive_until(
      [&rig] { return rig.row(0).front().startsWith("Dec 20"); }, 5s));
  CHECK(rig.top() == 0);
  CHECK(rig.table().hasActiveFocus());

  // A box takes its column away.
  rig.harness().click(*item_named(rig.harness(), "legendSeries1"));
  REQUIRE(mov::test::drive_until(
      [&rig] {
        return rig.heads() ==
               QStringList{"Observed", "Residual", "m above MLLW", "m"};
      },
      5s));
  for (const int series : {0, 2}) {
    rig.chart().setVisible(series, false);
  }
  REQUIRE(mov::test::drive_until([&rig] { return rig.count() == 0; }, 5s));
  rig.settle();
  REQUIRE(rig.shown("tableNothingShown").size() == 1);
  CHECK(rig.shown("tableNothingShown").front()->property("text").toString() ==
        QStringLiteral("Every series is hidden"));
}

TEST_CASE("The table's keys move a row and read it out",
          "[ui][expanded_chart][chart_table]") {
  TableRig rig;
  rig.table().forceActiveFocus(Qt::TabFocusReason);
  const mov::test::Announcements spoken;
  CHECK(rig.current() == 0);
  rig.press(Qt::Key_Up);
  CHECK(rig.current() == 0);
  rig.press(Qt::Key_Down);
  rig.press(Qt::Key_Down);
  CHECK(rig.current() == 2);
  // Once, where the key came to rest.
  REQUIRE(
      mov::test::drive_until([&] { return not spoken.heard().empty(); }, 5s));
  REQUIRE(spoken.heard().size() == 1);
  CHECK(spoken.heard().front().message.toStdString() ==
        "Dec 19, 00:12 CST: Observed 0.058 m, Predicted 0.0064 m, "
        "Residual 0.0516 m");

  const auto in_view = [&rig] {
    const QRectF row = ExpandedRig::in_window(
        *item_named(rig.harness(), QStringLiteral("tableRow%1")
                                       .arg(rig.current())
                                       .toLatin1()
                                       .constData()));
    const QRectF list = ExpandedRig::in_window(rig.list());
    return row.top() >= list.top() and row.bottom() <= list.bottom();
  };
  rig.press(Qt::Key_PageDown);
  const int page = rig.current() - 2;
  CHECK(page > 10);
  CHECK(in_view());
  rig.press(Qt::Key_PageDown);
  CHECK(in_view());
  rig.press(Qt::Key_PageUp);
  rig.press(Qt::Key_PageUp);
  CHECK(rig.current() == 2);
  rig.press(Qt::Key_End);
  CHECK(rig.current() == 720);
  CHECK(in_view());
  rig.press(Qt::Key_Home);
  CHECK(rig.current() == 0);
  CHECK(in_view());
}

TEST_CASE("A series shown or hidden leaves the table's rows where they are",
          "[ui][expanded_chart][chart_table]") {
  TableRig rig;
  rig.table().forceActiveFocus(Qt::TabFocusReason);
  rig.press(Qt::Key_End);
  for (int i = 0; i < 100; ++i) {
    rig.press(Qt::Key_Up);
  }
  const int current = rig.current();
  const int top = rig.top();
  REQUIRE(current == 620);
  REQUIRE(top > 0);
  rig.chart().setVisible(chart::gauge::residual, false);
  REQUIRE(
      mov::test::drive_until([&rig] { return rig.heads().size() == 4; }, 5s));
  rig.settle();
  CHECK(rig.top() == top);
  CHECK(rig.current() == current);
  CHECK(mov::test::focus_ring_shown(*item_named(rig.harness(), "tableRow620")));
}

TEST_CASE("A press in the table takes the row and the focus, without a ring",
          "[ui][expanded_chart][chart_table]") {
  TableRig rig;
  rig.harness().click(*item_named(rig.harness(), "tableRow3"));
  CHECK(rig.current() == 3);
  CHECK(rig.table().hasActiveFocus());
  CHECK_FALSE(
      mov::test::focus_ring_shown(*item_named(rig.harness(), "tableRow3")));
}

TEST_CASE("A segment pressed by a screen reader has the focus",
          "[ui][expanded_chart][chart_table]") {
  TableRig rig;
  // Not the view that goes, which would lose it to nobody.
  rig.table().forceActiveFocus(Qt::TabFocusReason);
  REQUIRE(QMetaObject::invokeMethod(&rig.segment("Chart"), "click"));
  rig.settle();
  CHECK(rig.view().isEnabled());
  CHECK(rig.segment("Chart").hasActiveFocus());
}

TEST_CASE("Columns that do not fit scroll with their heads",
          "[ui][expanded_chart][chart_table]") {
  auto specs = chart::gauge_specs();
  while (specs.size() < 9) {
    specs.push_back(specs.front());
  }
  TableRig rig{mov::test::chart_view::all_shown(specs)};
  rig.table().forceActiveFocus(Qt::TabFocusReason);
  const auto left = [&rig](const char* name) {
    return ExpandedRig::in_window(*ExpandedRig::all(rig.table(), name).front())
        .left();
  };
  const double head = left("tableColumn1");
  const double cell = left("tableCell1");
  CHECK(head == cell);
  CHECK(rig.hint().contains(QStringLiteral("← → scroll the columns")));
  // They are at their least width.
  rig.press(Qt::Key_Right);
  CHECK(left("tableColumn1") == head - 112.0);
  CHECK(left("tableCell1") == cell - 112.0);
  for (int i = 0; i < 20; ++i) {
    rig.press(Qt::Key_Right);
  }
  // The last one ends where the scroll indicator begins.
  const QRectF last = ExpandedRig::in_window(
      *ExpandedRig::all(rig.table(), "tableColumn8").front());
  CHECK(last.right() == ExpandedRig::in_window(
                            *item_named(rig.harness(), "tableScrollIndicator"))
                            .left());
  for (int i = 0; i < 20; ++i) {
    rig.press(Qt::Key_Left);
  }
  CHECK(left("tableColumn1") == head);
}

TEST_CASE(
    "The table is a list of rows to a screen reader, and the chart under "
    "it is none",
    "[ui][expanded_chart][chart_table]") {
  TableRig rig;
  rig.chart().zoomAt(0.0, 0.02);
  rig.merged(15);
  const std::string tree = rig.harness().accessibility_tree().toStdString();
  CAPTURE(tree);
  CHECK(tree.contains("List \"Water level chart, Pensacola, as a table\""));
  CHECK(tree.contains("ListItem \"Dec 19, 00:06 CST: Observed 0.05"));
  // The panel's stays in the window behind the dialog.
  CHECK_FALSE(tree.substr(tree.find("Dialog"))
                  .contains("Chart \"Water level chart, Pensacola\""));
}

TEST_CASE("Tab goes from Chart | Table to Close, the boxes and the table",
          "[ui][expanded_chart][chart_table]") {
  TableRig rig;
  rig.table().forceActiveFocus(Qt::TabFocusReason);
  QStringList order;
  for (int i = 0; i < 6; ++i) {
    mov::test::tab(rig.harness());
    const QQuickItem* const item = rig.harness().window().activeFocusItem();
    order << (item->inherits("QQuickTabButton")
                  ? item->property("text").toString()
                  : item->objectName());
  }
  CHECK(order == QStringList{"Table", "closeButton", "legendSeries0",
                             "legendSeries1", "legendSeries2", "chartTable"});
}

TEST_CASE("The keyboard's crosshair does not stay under the table",
          "[ui][expanded_chart][chart_table]") {
  TableRig rig;
  rig.choose("Chart");
  rig.view().forceActiveFocus(Qt::TabFocusReason);
  rig.harness().press_key(Qt::Key_Right);
  rig.settle();
  REQUIRE(rig.surface().cursor().keyed);
  rig.choose("Table");
  CHECK_FALSE(rig.surface().cursor().shown);
  // So one Escape closes.
  rig.harness().press_key(Qt::Key_Escape);
  CHECK(mov::test::wait_until_closed(rig.dialog()));
}

TEST_CASE("In the smallest window three columns fit beside the indicator",
          "[ui][expanded_chart][chart_table]") {
  TableRig rig{whole_gauge(), mov::test::expanded_chart::Window::least};
  const QRectF last = ExpandedRig::in_window(
      *ExpandedRig::all(rig.table(), "tableColumn2").front());
  CHECK(last.width() < 144.0);
  CHECK(last.right() <= ExpandedRig::in_window(
                            *item_named(rig.harness(), "tableScrollIndicator"))
                            .left());
  for (const char* const name : {"tableCell0", "tableCell1", "tableCell2"}) {
    CAPTURE(name);
    CHECK_FALSE(ExpandedRig::all(rig.table(), name)
                    .front()
                    ->property("truncated")
                    .toBool());
  }
  CHECK_FALSE(rig.hint().contains(QStringLiteral("← →")));
  rig.table().forceActiveFocus(Qt::TabFocusReason);
  rig.press(Qt::Key_Right);
  CHECK(rig.list().property("contentX").toDouble() == 0.0);
}

TEST_CASE("The table's keys zoom the window and say it",
          "[ui][expanded_chart][chart_table]") {
  TableRig rig;
  rig.table().forceActiveFocus(Qt::TabFocusReason);
  const auto description = [&rig] {
    return mov::test::accessible_description(rig.table());
  };
  const auto zoomed = [&rig] {
    return rig.chart().viewport()->window() != rig.chart().viewport()->span();
  };
  CHECK(description() == rig.chart().description());
  const QString whole = description();
  const mov::test::Announcements spoken;
  rig.press(Qt::Key_Plus);
  rig.settle();
  rig.merged(361);
  // About the middle: 36 of 72 hours.
  CHECK(rig.row(0).front() == QStringLiteral("Dec 19, 18:00 CST"));
  CHECK(description() != whole);
  rig.advance(app::ChartSurface::announce_time);
  REQUIRE(spoken.heard().size() == 1);
  CHECK(spoken.heard().front().message == rig.surface().window().full_text);
  rig.press(Qt::Key_Minus);
  CHECK_FALSE(zoomed());
  rig.press(Qt::Key_Equal);
  CHECK(zoomed());
  rig.press(Qt::Key_0);
  CHECK_FALSE(zoomed());
  // A shortcut's.
  rig.harness().press_key(Qt::Key_Plus, Qt::ControlModifier);
  CHECK_FALSE(zoomed());
}

TEST_CASE("The pointer's crosshair does not stay under the table",
          "[ui][expanded_chart][chart_table]") {
  TableRig rig;
  rig.choose("Chart");
  const QPointF on_plots = ExpandedRig::in_window(rig.view()).center();
  rig.harness().hover(on_plots);
  rig.settle();
  REQUIRE(rig.surface().cursor().shown);
  // From the keyboard: the pointer rests on the plots.
  rig.segment("Chart").forceActiveFocus(Qt::TabFocusReason);
  rig.harness().press_key(Qt::Key_Right);
  rig.settle();
  REQUIRE_FALSE(rig.view().isEnabled());
  CHECK_FALSE(rig.surface().cursor().shown);

  // Gone from the plots meanwhile, it has none when they come back.
  rig.harness().hover(QPointF{5.0, 5.0});
  rig.harness().press_key(Qt::Key_Left);
  rig.settle();
  REQUIRE(rig.view().isEnabled());
  CHECK_FALSE(rig.surface().cursor().shown);
}

TEST_CASE("The reader keeps their time when the rows change",
          "[ui][expanded_chart][chart_table]") {
  // Six-minute observations of three days, and an hourly prediction that
  // starts a day before them and ends a day after.
  const auto content = [] {
    auto specs = chart::gauge_specs();
    specs.resize(2);
    specs[1].begin = specs[0].begin - 24h;
    specs[1].step = 1h;
    specs[1].count = 121;
    return mov::test::chart_view::all_shown(specs);
  };
  TableRig rig{content()};
  const int all = rig.count();
  REQUIRE(all == 721 + 48);
  rig.table().forceActiveFocus(Qt::TabFocusReason);
  rig.press(Qt::Key_End);
  for (int i = 0; i < 300; ++i) {
    rig.press(Qt::Key_Up);
  }
  REQUIRE(rig.current() == all - 301);
  const QString current = rig.row(rig.current()).front();

  SECTION("a series hidden takes rows before it") {
    const QString top = rig.top_time();
    rig.chart().setVisible(chart::gauge::predicted, false);
    rig.merged_to(721);
    CHECK(rig.current() == all - 301 - 24);
    CHECK(rig.row(rig.current()).front() == current);
    CHECK(rig.top_time() == top);
  }
  SECTION("a wheel has moved the rows, not the current one") {
    REQUIRE(rig.list().setProperty("contentY", 100 * 28.0));
    rig.settle();
    const QString top = rig.top_time();
    rig.chart().setVisible(chart::gauge::predicted, false);
    rig.merged_to(721);
    CHECK(rig.top() == 100 - 24);
    CHECK(rig.top_time() == top);
    CHECK(rig.current() == all - 301 - 24);
  }
  SECTION("content replaced over the same window") {
    const int top = rig.top();
    const QString time = rig.top_time();
    // The rows go at once, and come when the pool has merged their times.
    mov::test::GlobalPool pool{1};
    pool.hold(1);
    REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 10s));
    rig.chart().set_content(
        content(), app::Restore{.state = mov::test::must(rig.chart().state())});
    REQUIRE(rig.count() == 0);
    pool.release();
    rig.merged_to(all);
    CHECK(rig.current() == all - 301);
    CHECK(rig.top() == top);
    // Where the list shows it.
    CHECK(ExpandedRig::in_window(
              *item_named(
                  rig.harness(),
                  QStringLiteral("tableRow%1").arg(top).toLatin1().constData()))
              .top() == ExpandedRig::in_window(rig.list()).top());
    CHECK(rig.top_time() == time);
  }
  SECTION("a window without the time") {
    rig.chart().zoomAt(0.0, 0.1);  // the first twelve hours: all before it
    rig.merged_to(12);
    CHECK(rig.current() == 11);
  }
}

TEST_CASE("Another window keeps the rows that show, and their cells",
          "[ui][expanded_chart][chart_table]") {
  TableRig rig;
  rig.chart().zoomAt(0.0, 0.5);
  rig.merged(361);
  const auto labels = [&rig] {
    auto all = ExpandedRig::all(rig.list(), "tableCell0");
    std::ranges::sort(all);
    return all;
  };
  const auto before = labels();
  REQUIRE(before.size() > 10);
  const QString first = rig.row(0).front();
  rig.chart().panBy(0.5);
  REQUIRE(
      mov::test::drive_until([&] { return rig.row(0).front() != first; }, 5s));
  rig.settle();
  CHECK(labels() == before);
}

TEST_CASE("A key's row is not read out once other times have come",
          "[ui][expanded_chart][chart_table]") {
  TableRig rig;
  rig.table().forceActiveFocus(Qt::TabFocusReason);
  const auto* const rested = rig.table().findChild<QObject*>("rowRested");
  REQUIRE(rested != nullptr);
  rig.press(Qt::Key_Down);
  rig.chart().zoomAt(1.0, 0.5);
  rig.merged(361);
  CHECK_FALSE(rested->property("running").toBool());
}
