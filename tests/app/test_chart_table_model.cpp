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
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "chart_test_support.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_table_model.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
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
  explicit Rig(app::ChartContent content, core::Time now = t0 + 96h)
      : time{now} {
    chart.set_content(std::move(content), app::Reset{});
    model.setChart(&chart);
  }

  /// The rows of the last merge.
  Rig& merged() {
    REQUIRE(mov::test::drive_until([this] { return model.ready(); }, 5s));
    return *this;
  }
  /// The same after `change`, which leaves the table as it was meanwhile. The
  /// rows may come within it, when the pool is quick.
  template <class F>
  void after(F change) {
    const SignalCount resets{model, &QAbstractItemModel::modelReset};
    const SignalCount columns{model, &ChartTableModel::columnsChanged};
    change();
    REQUIRE(mov::test::drive_until(
        [&] { return resets.count + columns.count > 0; }, 5s));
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
  CHECK_FALSE(rig.model.ready());
  pool.release();
  rig.merged();

  REQUIRE(rig.model.columns().size() == 2);
  CHECK(rig.model.columns()[0].label == QStringLiteral("Observed"));
  CHECK(rig.model.columns()[0].unit == QStringLiteral("m"));
  CHECK_FALSE(rig.model.columns()[0].predicted);
  CHECK(rig.model.columns()[1].label == QStringLiteral("Predicted"));
  CHECK(rig.model.columns()[1].predicted);

  std::vector<std::string> rows;
  for (int row = 0; row < rig.model.rowCount({}); ++row) {
    rows.push_back(rig.row(row).toStdString());
  }
  // Only a sample of just that time is in a cell, Missing ones as such.
  CHECK(rows ==
        std::vector<std::string>{
            "Dec 19, 00:00 CST | 0.000 | 0.500",
            "Dec 19, 00:06 CST | Missing | —", "Dec 19, 00:10 CST | — | 0.750",
            "Dec 19, 00:12 CST | Dry | —", "Dec 19, 00:18 CST | 0.750 | —",
            "Dec 19, 00:20 CST | — | 1.000", "Dec 19, 00:24 CST | 1.000 | —",
            "Dec 19, 00:30 CST | 1.250 | 1.250"});
  CHECK(rig.cells(0)[0].state == State::Value);
  CHECK(rig.cells(1)[0].state == State::Missing);
  CHECK(rig.cells(1)[1].state == State::NoSample);
  CHECK(rig.cells(3)[0].state == State::Dry);
  CHECK(rig.text(1, ChartTableModel::SpokenRole).toStdString() ==
        "Dec 19, 00:06 CST: Observed missing, Predicted no value");
  CHECK(rig.text(7, ChartTableModel::SpokenRole).toStdString() ==
        "Dec 19, 00:30 CST: Observed 1.250 m, Predicted 1.250 m");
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
  CHECK(rig.model.ready());
}

TEST_CASE("only the last merge asked for is shown",
          "[app][chart][chart_table]") {
  GlobalPool pool{1};
  Rig rig{content_from(gauge_specs())};
  rig.merged();
  const SignalCount resets{rig.model, &QAbstractItemModel::modelReset};
  pool.hold(1);
  rig.chart.zoomAt(0.0, 0.5);
  rig.chart.zoomAt(0.0, 0.5);
  rig.chart.zoomAt(0.0, 0.5);
  // The table stays as it was until its rows come.
  CHECK(rig.model.rowCount({}) == 721);
  CHECK(rig.model.ready());
  pool.release();
  REQUIRE(mov::test::drive_until([&] { return resets.count > 0; }, 5s));
  REQUIRE(rig.model.rowCount({}) < 100);
  CHECK(resets.count == 1);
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
  const SignalCount resets{rig.model, &QAbstractItemModel::modelReset};
  rig.chart.set_content(two_steps(), app::Reset{});
  CHECK(rig.model.rowCount({}) == 0);
  CHECK(rig.model.columns().isEmpty());
  CHECK_FALSE(rig.model.ready());
  pool.release();
  rig.merged();
  CHECK(rig.model.rowCount({}) == 8);
  CHECK(resets.count == 2);

  // No content has no rows, and that is known.
  rig.chart.set_content(app::ChartContent{}, app::Reset{});
  CHECK(rig.model.rowCount({}) == 0);
  CHECK(rig.model.ready());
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
  const SignalCount resets{model, &QAbstractItemModel::modelReset};
  pool.release();
  REQUIRE(mov::test::drive_until(
      [] { return QThreadPool::globalInstance()->activeThreadCount() == 0; },
      5s));
  // What the pool sent this thread comes before this.
  bool delivered = false;
  QMetaObject::invokeMethod(
      &model, [&delivered] { delivered = true; }, Qt::QueuedConnection);
  REQUIRE(mov::test::drive_until([&] { return delivered; }, 5s));
  CHECK(resets.count == 0);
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
  const SignalCount resets{rig.model, &QAbstractItemModel::modelReset};
  rig.after([&] { rig.chart.setVisible(gauge::residual, true); });
  CHECK(rig.model.columns().size() == 3);
  CHECK(rig.cells(0).size() == 3);
  CHECK(resets.count == 0);
}
