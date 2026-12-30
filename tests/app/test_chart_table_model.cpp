// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// ChartTableModel (mov/app/chart_table_model.hpp; docs/chart-design.md §7.2):
// which rows the table has, what is in them, and that only the last merge
// asked for is shown.

#include <QAbstractItemModel>
#include <QList>
#include <QMetaObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <vector>

#include "chart_test_support.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_table_model.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/series_display.hpp"

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using app::ChartTableModel;
using mov::test::GlobalPool;
using mov::test::ManualTime;
using namespace mov::test::chart;
using State = app::ReadoutListModel::State;

namespace {

/// A model over a chart whose clock the test moves.
struct Rig {
  explicit Rig(app::ChartContent content, core::Time now = t0 + 96h,
               ChartTableModel::Merge merge = &core::merged_times)
      : time{now}, model{merge} {
    chart.set_content(std::move(content), app::Reset{});
    model.setChart(&chart);
  }

  /// The rows of the last merge.
  Rig& merged() {
    REQUIRE(mov::test::drive_until(
        [this] {
          return model.rowCount({}) > 0 or not model.emptyText().isEmpty();
        },
        5s));
    return *this;
  }
  /// The same after `change`, which leaves the table as it was meanwhile. The
  /// rows may come within it, when the pool is quick.
  template <class F>
  void after(F change) {
    const SignalCount times{model, &ChartTableModel::timesChanged};
    const SignalCount columns{model, &ChartTableModel::columnsChanged};
    change();
    REQUIRE(mov::test::drive_until(
        [&] { return times.count + columns.count > 0; }, 5s));
  }

  [[nodiscard]] QString text(int row, int role) const {
    return model.data(model.index(row), role).toString();
  }
  /// A row's time and its cells: "Dec 19, 00:00 CST | 0.50 | —".
  [[nodiscard]] QString row(int row) const {
    QStringList out{text(row, ChartTableModel::TimeRole)};
    for (const app::ChartTableCell& cell : cells(row)) {
      out << cell.text;
    }
    return out.join(QStringLiteral(" | "));
  }
  [[nodiscard]] QList<app::ChartTableCell> cells(int row) const {
    return model.data(model.index(row), ChartTableModel::CellsRole)
        .value<QList<app::ChartTableCell>>();
  }

  ManualTime time;
  app::Chart chart{time, time};
  ChartTableModel model;
};

/// Six-minute levels, one of them Missing and one Dry, and a prediction every
/// ten minutes: they meet at the full and the half hour.
[[nodiscard]] app::ChartContent two_steps() {
  return content_from({{.step = 6min,
                        .count = 6,
                        .sample = [](std::size_t i) -> core::Sample {
                          return i == 1   ? core::Sample{core::Missing{}}
                                 : i == 2 ? core::Sample{core::Dry{}}
                                          : core::finite_or_missing(
                                                0.25 * static_cast<double>(i));
                        }},
                       {.role = view::SeriesRole::predicted,
                        .quantity = core::Quantity::water_level_prediction,
                        .step = 10min,
                        .count = 4,
                        .sample = values({0.5, 0.75, 1.0, 1.25})}});
}

}  // namespace

TEST_CASE("the table has a row per time and a column per shown series",
          "[app][chart][chart_table]") {
  GlobalPool pool{1};
  pool.hold(1);
  Rig rig{two_steps()};
  CHECK(rig.model.rowCount({}) == 0);
  CHECK(rig.model.emptyText().isEmpty());
  pool.release();
  rig.merged();
  CHECK(rig.model.emptyText().isEmpty());

  REQUIRE(rig.model.columns().size() == 2);
  CHECK(rig.model.columns()[0].label == QStringLiteral("Observed"));
  CHECK(rig.model.columns()[0].unit == QStringLiteral("m"));
  CHECK(rig.model.columns()[0].pattern ==
        static_cast<int>(view::LinePattern::solid));
  CHECK(rig.model.columns()[1].label == QStringLiteral("Predicted"));
  CHECK(rig.model.columns()[1].pattern ==
        static_cast<int>(view::LinePattern::short_dashes));

  std::vector<std::string> rows;
  for (int row = 0; row < rig.model.rowCount({}); ++row) {
    rows.push_back(rig.row(row).toStdString());
  }
  // Only a sample of just that time is in a cell, Missing ones as such.
  CHECK(rows ==
        std::vector<std::string>{
            "Dec 19, 00:00 CST | 0.00 | 0.50",
            "Dec 19, 00:06 CST | Missing | —", "Dec 19, 00:10 CST | — | 0.75",
            "Dec 19, 00:12 CST | Dry | —", "Dec 19, 00:18 CST | 0.75 | —",
            "Dec 19, 00:20 CST | — | 1.00", "Dec 19, 00:24 CST | 1.00 | —",
            "Dec 19, 00:30 CST | 1.25 | 1.25"});
  CHECK(rig.cells(0)[0].state == State::Value);
  CHECK(rig.cells(1)[0].state == State::Missing);
  CHECK(rig.cells(1)[1].state == State::NoSample);
  CHECK(rig.cells(3)[0].state == State::Dry);
  CHECK(rig.text(1, ChartTableModel::SpokenRole).toStdString() ==
        "Dec 19, 00:06 CST: Observed missing, Predicted no value");
  CHECK(rig.text(7, ChartTableModel::SpokenRole).toStdString() ==
        "Dec 19, 00:30 CST: Observed 1.25 m, Predicted 1.25 m");
}

TEST_CASE("the table follows the window and what is hidden",
          "[app][chart][chart_table]") {
  // 72 hours of six minutes, the last sample at the end.
  Rig rig{content_from(gauge_specs())};
  rig.merged();
  CHECK(rig.model.rowCount({}) == 721);

  // From 24:00 until just before 36:00: the window's end is not in it.
  rig.after(
      [&] { rig.chart.setWindowEnd((t0 + 36h).time_since_epoch().count()); });
  rig.after(
      [&] { rig.chart.setWindowStart((t0 + 24h).time_since_epoch().count()); });
  CHECK(rig.model.rowCount({}) == 120);
  CHECK(rig.text(0, ChartTableModel::TimeRole) ==
        QStringLiteral("Dec 20, 00:00 CST"));
  CHECK(rig.text(119, ChartTableModel::TimeRole) ==
        QStringLiteral("Dec 20, 11:54 CST"));

  rig.after([&] { rig.chart.setVisible(gauge::observed, false); });
  REQUIRE(rig.model.columns().size() == 1);
  CHECK(rig.model.columns()[0].label == QStringLiteral("Predicted"));
  CHECK(rig.cells(0).size() == 1);
  rig.after([&] { rig.chart.setVisible(gauge::predicted, false); });
  CHECK(rig.model.columns().isEmpty());
  CHECK(rig.model.rowCount({}) == 0);
  CHECK(rig.model.emptyText() == QStringLiteral("Every series is hidden"));
}

TEST_CASE("while the window goes on the table shows one of a moment ago",
          "[app][chart][chart_table]") {
  GlobalPool pool{1};
  Rig rig{content_from(gauge_specs())};
  rig.merged();
  const SignalCount changes{rig.model, &ChartTableModel::timesChanged};
  std::vector<int> rows;
  QObject::connect(&rig.model, &ChartTableModel::timesChanged, &rig.model,
                   [&] { rows.push_back(rig.model.rowCount({})); });
  pool.hold(1);
  rig.chart.zoomAt(0.0, 0.5);
  rig.chart.zoomAt(0.0, 0.5);
  rig.chart.zoomAt(0.0, 0.5);
  // The table stays as it was until its rows come.
  CHECK(rig.model.rowCount({}) == 721);
  pool.release();
  REQUIRE(mov::test::drive_until([&] { return changes.count == 2; }, 5s));
  // The first of the three, whose merge was under way, then the last.
  REQUIRE(rows.size() == 2);
  CHECK(rows[0] > 300);
  CHECK(rows[1] < 100);
}

TEST_CASE("a merge of other series than are shown is not shown",
          "[app][chart][chart_table]") {
  GlobalPool pool{1};
  Rig rig{content_from(gauge_specs())};
  rig.merged();
  std::vector<std::size_t> columns;
  QObject::connect(&rig.model, &ChartTableModel::timesChanged, &rig.model, [&] {
    columns.push_back(static_cast<std::size_t>(rig.model.columns().size()));
  });
  pool.hold(1);
  rig.chart.zoomAt(0.0, 0.5);  // of two series, under way
  rig.chart.setVisible(gauge::predicted, false);
  pool.release();
  REQUIRE(mov::test::drive_until([&] { return not columns.empty(); }, 5s));
  CHECK(columns == std::vector<std::size_t>{1});
}

TEST_CASE("another window changes the rows and resets none",
          "[app][chart][chart_table]") {
  Rig rig{content_from(gauge_specs())};
  rig.merged();
  const SignalCount resets{rig.model, &QAbstractItemModel::modelReset};
  const SignalCount removed{rig.model, &QAbstractItemModel::rowsRemoved};
  const SignalCount inserted{rig.model, &QAbstractItemModel::rowsInserted};
  const SignalCount changed{rig.model, &QAbstractItemModel::dataChanged};
  rig.after([&] { rig.chart.zoomAt(0.0, 0.5); });
  CHECK(removed.count == 1);
  CHECK(changed.count == 1);
  const int half = rig.model.rowCount({});
  rig.after([&] { rig.chart.panBy(0.5); });
  // It begins just after a sample now, where it began at one.
  CHECK(rig.model.rowCount({}) == half - 1);
  CHECK(removed.count == 2);
  CHECK(changed.count == 2);
  rig.after([&] { rig.chart.resetZoom(); });
  CHECK(inserted.count == 1);
  CHECK(resets.count == 0);
}

TEST_CASE(
    "other content empties the table at once, and no merge fills it "
    "with the old rows",
    "[app][chart][chart_table]") {
  GlobalPool pool{1};
  Rig rig{content_from(gauge_specs())};
  rig.merged();
  pool.hold(1);
  rig.chart.zoomAt(0.0, 0.5);  // under way when the content goes
  const SignalCount changes{rig.model, &ChartTableModel::timesChanged};
  rig.chart.set_content(two_steps(), app::Reset{});
  CHECK(rig.model.rowCount({}) == 0);
  CHECK(rig.model.columns().isEmpty());
  CHECK(rig.model.emptyText().isEmpty());
  pool.release();
  rig.merged();
  CHECK(rig.model.rowCount({}) == 8);
  CHECK(changes.count == 2);

  // No content has no rows, and that is known.
  rig.chart.set_content(app::ChartContent{}, app::Reset{});
  CHECK(rig.model.rowCount({}) == 0);
  CHECK(rig.model.emptyText() == QStringLiteral("No values here"));
}

TEST_CASE("a model that goes, or whose chart does, leaves a merge to end alone",
          "[app][chart][chart_table]") {
  GlobalPool pool{1};
  ManualTime time{t0 + 96h};
  auto chart = std::make_unique<app::Chart>(time, time);
  chart->set_content(content_from(gauge_specs()), app::Reset{});
  auto gone = std::make_unique<ChartTableModel>();
  ChartTableModel model;
  pool.hold(1);
  gone->setChart(chart.get());
  model.setChart(chart.get());
  gone.reset();
  chart.reset();
  CHECK(model.chart() == nullptr);
  const SignalCount changes{model, &ChartTableModel::timesChanged};
  pool.release();
  REQUIRE(mov::test::drive_until(
      [] { return QThreadPool::globalInstance()->activeThreadCount() == 0; },
      5s));
  // What the pool sent this thread comes before this.
  bool delivered = false;
  QMetaObject::invokeMethod(
      &model, [&delivered] { delivered = true; }, Qt::QueuedConnection);
  REQUIRE(mov::test::drive_until([&] { return delivered; }, 5s));
  CHECK(changes.count == 0);
  CHECK(model.rowCount({}) == 0);
}

TEST_CASE("nothing is missing in the table before its time has come",
          "[app][chart][chart_table]") {
  Rig rig{content_from({{.step = 1h, .count = 4, .sample = all_missing()}}),
          t0 + 90min};
  rig.merged();
  const auto states = [&rig] {
    std::vector<int> out;
    for (int row = 0; row < rig.model.rowCount({}); ++row) {
      out.push_back(rig.cells(row)[0].state);
    }
    return out;
  };
  CHECK(states() == std::vector<int>{State::Missing, State::Missing,
                                     State::NoSample, State::NoSample});
  const SignalCount changed{rig.model, &QAbstractItemModel::dataChanged};
  rig.time.advance(30min);
  CHECK(changed.count == 30);
  CHECK(states() == std::vector<int>{State::Missing, State::Missing,
                                     State::Missing, State::NoSample});
}

TEST_CASE("a series shown among the same times leaves the rows be",
          "[app][chart][chart_table]") {
  Rig rig{content_from(gauge_specs())};
  rig.merged();
  const SignalCount changes{rig.model, &ChartTableModel::timesChanged};
  rig.after([&] { rig.chart.setVisible(gauge::residual, true); });
  CHECK(rig.model.columns().size() == 3);
  CHECK(rig.cells(0).size() == 3);
  CHECK(changes.count == 0);
}

TEST_CASE("a value has the digits of its series, whatever the window and boxes",
          "[app][chart][chart_table]") {
  // A flood: its axis would do with one decimal, and the prediction beside it
  // has one more than the gauge.
  const auto flood = [](double second) -> SampleAt {
    return [second](std::size_t i) {
      return core::finite_or_missing(i == 1 ? second : 23.5);
    };
  };
  Rig rig{content_from({{.step = 1h, .count = 40, .sample = flood(12.34)},
                        {.role = view::SeriesRole::predicted,
                         .quantity = core::Quantity::water_level_prediction,
                         .step = 1h,
                         .count = 40,
                         .sample = flood(12.345)}})};
  rig.merged();
  CHECK(rig.row(1).toStdString() == "Dec 19, 01:00 CST | 12.34 | 12.345");
  CHECK(rig.row(2).toStdString() == "Dec 19, 02:00 CST | 23.50 | 23.500");
  // A window of equal values alone, and the finer series hidden.
  rig.after([&] { rig.chart.zoomAt(1.0, 0.5); });
  CHECK(rig.row(0).toStdString() == "Dec 19, 20:00 CST | 23.50 | 23.500");
  rig.after([&] { rig.chart.setVisible(gauge::predicted, false); });
  CHECK(rig.row(0).toStdString() == "Dec 19, 20:00 CST | 23.50");
}

TEST_CASE("a time has its year when the chart's span needs it",
          "[app][chart][chart_table]") {
  // Dec 19 to Jan 8, zoomed to its first days.
  Rig rig{content_from({{.step = 24h,
                         .count = 21,
                         .sample = values(std::vector<double>(21, 1.0))}})};
  rig.merged();
  CHECK(rig.text(0, ChartTableModel::TimeRole).toStdString() ==
        "Dec 19, 2026, 00:00 CST");
  rig.after([&] { rig.chart.zoomAt(0.0, 0.25); });
  CHECK(rig.model.rowCount({}) <= 10);
  CHECK(rig.text(0, ChartTableModel::TimeRole).toStdString() ==
        "Dec 19, 2026, 00:00 CST");
}

TEST_CASE("a merge that fails leaves no rows and says so",
          "[app][chart][chart_table]") {
  // The first window's merge is fine, a narrower one's is not.
  Rig rig{content_from(gauge_specs()), t0 + 96h,
          [](std::span<const std::span<const core::Time>> axes) {
            if (axes.front().size() < 721) {
              throw std::bad_alloc{};
            }
            return core::merged_times(axes);
          }};
  rig.merged();
  REQUIRE(rig.model.rowCount({}) == 721);
  rig.after([&] { rig.chart.zoomAt(0.0, 0.5); });
  CHECK(rig.model.rowCount({}) == 0);
  CHECK(rig.model.columns().size() == 2);
  CHECK(rig.model.emptyText() == QStringLiteral("The table could not be made"));
  // The next window is tried again.
  rig.after([&] { rig.chart.resetZoom(); });
  CHECK(rig.model.rowCount({}) == 721);
  CHECK(rig.model.emptyText().isEmpty());
}

TEST_CASE("a time has its row, or the next one, or the last",
          "[app][chart][chart_table]") {
  GlobalPool pool{1};
  pool.hold(1);
  Rig rig{two_steps()};
  CHECK(std::isnan(rig.model.timeAt(0)));
  CHECK(rig.model.rowFrom(0.0) == -1);
  pool.release();
  rig.merged();
  const auto ms = [](core::Time at) {
    return static_cast<double>(at.time_since_epoch().count());
  };
  CHECK(rig.model.timeAt(2) == ms(t0 + 10min));
  CHECK(std::isnan(rig.model.timeAt(-1)));
  CHECK(std::isnan(rig.model.timeAt(8)));
  for (int row = 0; row < rig.model.rowCount({}); ++row) {
    CHECK(rig.model.rowFrom(rig.model.timeAt(row)) == row);
  }
  CHECK(rig.model.rowFrom(ms(t0 - 1h)) == 0);
  CHECK(rig.model.rowFrom(ms(t0 + 7min)) == 2);
  CHECK(rig.model.rowFrom(ms(t0 + 1h)) == 7);
  CHECK(rig.model.rowFrom(std::nan("")) == 0);
}
