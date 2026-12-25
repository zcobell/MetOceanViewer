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
  explicit TableRig(app::ChartContent content = whole_gauge())
      : ExpandedRig{std::move(content)} {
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
  /// Waits for rows, and lays them out.
  void merged() {
    REQUIRE(mov::test::drive_until([this] { return count() > 0; }, 5s));
    settle();
    to_first_row();
  }
  /// Waits for the rows of a narrower window, `most` or fewer.
  void merged(int most) {
    REQUIRE(mov::test::drive_until(
        [&] { return count() > 0 and count() <= most; }, 5s));
    settle();
    to_first_row();
    static_cast<void>(grab());
  }
  /// Other rows scroll to the first one on the event loop's next turn.
  void to_first_row() {
    bool turned = false;
    QMetaObject::invokeMethod(
        &list(), [&turned] { turned = true; }, Qt::QueuedConnection);
    REQUIRE(mov::test::drive_until([&turned] { return turned; }, 5s));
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
  /// The first row that shows whole.
  [[nodiscard]] int top() {
    return static_cast<int>(list().property("contentY").toDouble() / 28.0);
  }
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
        QStringList{"Dec 19, 00:00 CST", "0.050", "0.000", "0.050"});
  CHECK(rig.view().opacity() == 0.0);
  CHECK_FALSE(rig.view().isEnabled());
  const auto hint = [&rig] {
    return rig.shown("legendHint").front()->property("text").toString();
  };
  CHECK(hint().startsWith(QStringLiteral("↑ ↓ move")));

  rig.choose("Chart");
  CHECK(rig.shown("chartTable").isEmpty());
  CHECK(rig.view().opacity() == 1.0);
  CHECK(rig.view().isEnabled());
  CHECK(hint().startsWith(QStringLiteral("Drag to pan")));

  // Opened again it is the chart, whatever was left.
  rig.choose("Table");
  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(mov::test::wait_until_closed(rig.dialog()));
  rig.open();
  CHECK(rig.shown("chartTable").isEmpty());
  CHECK(rig.view().hasActiveFocus());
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
        "Dec 19, 00:12 CST: Observed 0.058 m, Predicted 0.006 m, "
        "Residual 0.052 m");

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
  rig.press(Qt::Key_Right);
  CHECK(left("tableColumn1") == head - 144.0);
  CHECK(left("tableCell1") == cell - 144.0);
  for (int i = 0; i < 20; ++i) {
    rig.press(Qt::Key_Right);
  }
  // The last one ends with the table.
  const QRectF last = ExpandedRig::in_window(
      *ExpandedRig::all(rig.table(), "tableColumn8").front());
  CHECK(last.right() == ExpandedRig::in_window(rig.table()).right());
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
