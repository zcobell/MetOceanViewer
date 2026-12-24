// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// app::ChartSurface (mov/app/chart_surface.hpp; docs/chart-design.md §6.1):
// one frame a turn, from one window and one content, in two levels; the
// crosshair, its readout and the line at now.

#include <QList>
#include <QObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "chart_test_support.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/timer.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/time_ticks.hpp"

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using Catch::Approx;
using mov::test::ManualTime;
using namespace mov::test::chart;
using Pane = app::PaneListModel;
using Row = app::ReadoutListModel;

namespace {

const core::Time after_the_data = t0 + 96h;

/// A chart whose panel is on screen.
struct Rig {
  explicit Rig(core::Time now = after_the_data) : time{now}, chart{time, time} {
    panel().setGeometry(panel_geometry());
    panel().setActive(true);
  }

  [[nodiscard]] app::ChartSurface& panel() { return *chart.panel(); }
  /// The next turn of the event loop.
  void turn() { time.advance(0ms); }
  void show(app::ChartContent content,
            const app::ContentPolicy& policy = app::Reset{}) {
    chart.set_content(std::move(content), policy);
    turn();
    static_cast<void>(panel().take_costs());
  }

  [[nodiscard]] QVariant pane(int row, int role) {
    return panel().panes()->data(panel().panes()->index(row), role);
  }
  [[nodiscard]] QVariant row(int series, int role) {
    return panel().readout()->data(panel().readout()->index(series), role);
  }
  [[nodiscard]] QStringList values() {
    QStringList out;
    for (int i = 0; i < panel().readout()->rowCount({}); ++i) {
      out << row(i, Row::TextRole).toString();
    }
    return out;
  }
  [[nodiscard]] app::ValueTickListModel& value_ticks(int row) {
    auto* const model =
        pane(row, Pane::ValueTicksRole).value<app::ValueTickListModel*>();
    REQUIRE(model != nullptr);
    return *model;
  }

  ManualTime time;
  app::Chart chart;
};

[[nodiscard]] QStringList texts(const QAbstractItemModel& model, int role) {
  QStringList out;
  for (int i = 0; i < model.rowCount(); ++i) {
    out << model.data(model.index(i, 0), role).toString();
  }
  return out;
}

/// The values `v`, a sample each; NaN is Missing.
[[nodiscard]] SampleAt values(std::vector<double> v) {
  return [v = std::move(v)](std::size_t i) {
    return core::finite_or_missing(v.at(i));
  };
}
constexpr double missing = std::numeric_limits<double>::quiet_NaN();

}  // namespace

// ---- Coalescing and levels ----

TEST_CASE("any number of inputs in one turn gives one frame",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.turn();
  static_cast<void>(rig.panel().take_costs());
  const SignalCount frames{rig.panel(), &app::ChartSurface::drawingChanged};
  const SignalCount cursors{rig.panel(), &app::ChartSurface::cursorChanged};

  rig.chart.set_content(content_from(gauge_specs()), app::Reset{});
  rig.chart.setVisible(2, true);
  for (int i = 0; i < 20; ++i) {
    rig.chart.zoomAt(0.5, 0.95);
    rig.panel().setHover(0.01 * i);
  }
  auto geometry = panel_geometry();
  geometry.width_px = 500.0;
  rig.panel().setGeometry(geometry);
  CHECK(frames.count == 0);  // nothing before the turn

  rig.turn();
  CHECK(frames.count == 1);
  CHECK(cursors.count == 1);
  const app::SurfaceCosts costs = rig.panel().take_costs();
  CHECK(costs.drawings == 1);
  CHECK(costs.readouts == 1);
  CHECK(costs.overviews == 0);  // the panel has none

  rig.turn();
  CHECK(frames.count == 1);
  CHECK(rig.panel().take_costs().readouts == 0);
}

TEST_CASE("the application's timers compute one frame a turn too",
          "[app][chart][chart_surface]") {
  const ManualTime clock{after_the_data};
  app::QtTimerSource timers;
  app::Chart chart{clock, timers};
  chart.panel()->setGeometry(panel_geometry());
  chart.panel()->setActive(true);
  chart.set_content(content_from(gauge_specs()), app::Reset{});
  const SignalCount frames{*chart.panel(), &app::ChartSurface::drawingChanged};
  for (int i = 0; i < 50; ++i) {
    chart.zoomAt(0.5, 0.99);
    chart.panel()->setHover(0.5);
  }
  CHECK(frames.count == 0);
  REQUIRE(mov::test::drive_until([&] { return frames.count > 0; }, 5s));
  CHECK(frames.count == 1);
  CHECK(chart.panel()->take_costs().drawings == 1);
}

TEST_CASE("a hover reads the crosshair and never refills a line",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));
  const SignalCount frames{rig.panel(), &app::ChartSurface::drawingChanged};
  const SignalCount cursors{rig.panel(), &app::ChartSurface::cursorChanged};
  for (int i = 1; i <= 10; ++i) {
    rig.panel().setHover(0.05 * i);
    rig.turn();
  }
  CHECK(cursors.count == 10);
  CHECK(frames.count == 0);
  const app::SurfaceCosts costs = rig.panel().take_costs();
  CHECK(costs.drawings == 0);
  CHECK(costs.readouts == 10);

  // The pointer at rest: nothing to say.
  rig.panel().setHover(0.5);
  rig.turn();
  CHECK(cursors.count == 10);
  CHECK(rig.panel().take_costs().readouts == 0);
}

TEST_CASE("the same geometry again invalidates nothing",
          "[app][chart][chart_surface]") {
  Rig rig;
  auto geometry = panel_geometry();
  geometry.zoom_pill_px = std::numeric_limits<double>::quiet_NaN();
  rig.panel().setGeometry(geometry);
  rig.show(content_from(gauge_specs()));
  rig.panel().setGeometry(geometry);  // NaN is not equal to itself
  rig.turn();
  CHECK(rig.panel().take_costs().drawings == 0);
}

TEST_CASE("an inactive surface computes nothing and catches up when shown",
          "[app][chart][chart_surface]") {
  Rig rig;
  app::ChartSurface& expanded = *rig.chart.expanded();
  expanded.setGeometry(panel_geometry());
  rig.show(content_from(gauge_specs()));
  expanded.setHover(0.5);
  rig.turn();
  CHECK(expanded.take_costs().readouts == 0);
  CHECK(expanded.panes()->rowCount({}) == 0);

  const SignalCount activated{expanded, &app::ChartSurface::activeChanged};
  expanded.setActive(true);
  rig.panel().setActive(false);
  rig.chart.zoomAt(0.5, 0.5);
  rig.turn();
  CHECK(activated.count == 1);
  CHECK(expanded.take_costs().drawings == 1);
  CHECK(rig.panel().take_costs().drawings == 0);

  // The window goes both ways.
  expanded.setActive(false);
  rig.panel().setActive(true);
  rig.turn();
  CHECK(rig.panel().take_costs().drawings == 1);
  CHECK(rig.panel().window() == expanded.window());

  // Nothing changed while it was away: nothing to compute.
  rig.panel().setActive(false);
  rig.panel().setActive(true);
  rig.turn();
  CHECK(rig.panel().take_costs().drawings == 0);
}

// ---- One frame, one window ----

TEST_CASE("a slot never sees half a frame", "[app][chart][chart_surface]") {
  Rig rig{t0 + 24h};
  rig.show(content_from(gauge_specs(), range(t0, t0 + 120h)));
  rig.panel().setHover(0.4);
  rig.chart.setVisible(2, true);
  rig.turn();

  const auto check_turn = [&rig](auto change) {
    const FrameWatch watch{rig.panel()};
    change();
    rig.turn();
    CHECK(watch.looks() > 0);
    CHECK(watch.only_whole_frames());
  };
  SECTION("zoom") {
    check_turn([&] { rig.chart.zoomAt(0.3, 0.2); });
  }
  SECTION("a pane goes") {
    check_turn([&] { rig.chart.setVisible(2, false); });
  }
  SECTION("the first pane goes") {
    check_turn([&] {
      rig.chart.setVisible(0, false);
      rig.chart.setVisible(1, false);
    });
  }
  SECTION("a pane comes back") {
    rig.chart.setVisible(2, false);
    rig.turn();
    check_turn([&] { rig.chart.setVisible(2, true); });
  }
  SECTION("content with fewer series") {
    check_turn([&] {
      rig.chart.set_content(content_from({gauge_specs()[1]}), app::Reset{});
    });
  }
  SECTION("content with more series, narrower") {
    auto geometry = panel_geometry();
    geometry.width_px = 200.0;
    auto specs = gauge_specs();
    specs.push_back({.role = view::SeriesRole::other,
                     .quantity = core::Quantity::air_temperature,
                     .unit = core::TemperatureUnit::celsius});
    check_turn([&] {
      rig.chart.set_content(content_from(specs), app::Keep{});
      rig.panel().setGeometry(geometry);
    });
  }
  SECTION("no content") {
    check_turn([&] { rig.chart.set_content({}, app::Reset{}); });
  }
  SECTION("a minute passes") {
    const FrameWatch watch{rig.panel()};
    rig.time.advance(1min);
    CHECK(watch.looks() > 0);
    CHECK(watch.only_whole_frames());
  }
}

TEST_CASE("a view made inside the panes' signals follows every model",
          "[app][chart][chart_surface]") {
  // As QML makes a pane's delegate: inside rowsInserted, with views of the
  // time ticks, the readout and the pane's own value ticks in it.
  Rig rig;
  rig.show(content_from(gauge_specs()));
  std::vector<std::unique_ptr<ModelMirror>> views;
  QObject::connect(
      rig.panel().panes(), &QAbstractItemModel::rowsInserted, &rig.panel(),
      [&](const QModelIndex&, int first, int last) {
        views.push_back(std::make_unique<ModelMirror>(*rig.panel().ticks()));
        views.push_back(std::make_unique<ModelMirror>(*rig.panel().readout()));
        for (int pane = first; pane <= last; ++pane) {
          views.push_back(std::make_unique<ModelMirror>(rig.value_ticks(pane)));
        }
      });
  const auto all_match = [&views] {
    return std::ranges::all_of(views, &ModelMirror::matches);
  };
  const auto made = [&views] { return std::exchange(views, {}).size(); };

  SECTION("another station: the chart was empty in between") {
    rig.show({});
    CHECK(views.empty());
    rig.show(content_from(gauge_specs()));
    CHECK(all_match());
    CHECK(made() == 3);
  }
  SECTION("a pane comes while the ticks thin out") {
    rig.chart.setVisible(2, true);
    auto narrow = panel_geometry();
    narrow.width_px = 150.0;
    rig.panel().setGeometry(narrow);
    rig.turn();
    CHECK(all_match());
    CHECK(made() == 3);
  }
  SECTION("content with more series and more panes") {
    auto specs = gauge_specs();
    specs.push_back({.role = view::SeriesRole::other,
                     .quantity = core::Quantity::air_temperature,
                     .unit = core::TemperatureUnit::celsius});
    rig.chart.zoomAt(0.5, 0.3);
    rig.show(content_from(specs), app::Keep{});
    CHECK(all_match());
    CHECK(made() == 3);
  }
}

TEST_CASE("lines, ticks and crosshair of a frame share its window",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));
  rig.chart.zoomAt(0.0, 0.25);
  rig.panel().setHover(0.5);
  rig.turn();
  // The next input is not yet drawn, and changes nothing that is.
  rig.chart.panBy(1.0);
  const app::ChartWindow window = rig.panel().window();
  CHECK(window.start_ms == static_cast<double>(t0.time_since_epoch().count()));
  CHECK(window.end_ms > window.start_ms);
  CHECK_FALSE(window.at_full_span);
  const auto line = rig.panel().lines(0);
  REQUIRE(line.size() == 1);
  CHECK(line.front().front().x() == window.start_ms);
  // The line runs on to the sample past the edge.
  CHECK(line.front().back().x() >= window.end_ms);
  CHECK(line.front().back().x() < window.end_ms + 3'600'000.0);
  const auto half = static_cast<double>(
      (rig.panel().drawing()->viewport.time_at(0.5) - t0).count());
  CHECK(rig.panel().cursor().x ==
        Approx(440.0 * half / (window.end_ms - window.start_ms)));
  // 18 hours over 440 px with 60 px a label: every 3 hours, on local times.
  CHECK(
      texts(*rig.panel().ticks(), app::TimeTickListModel::TextRole).mid(0, 3) ==
      QStringList{QStringLiteral("Dec 19"), QStringLiteral("03:00"),
                  QStringLiteral("06:00")});
}

TEST_CASE("an input from a slot goes into the turn after",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));
  // As QML answers a new pane with new heights, from inside the signal.
  int publishing = 0;
  int deepest = 0;
  QObject::connect(rig.panel().panes(), &QAbstractItemModel::rowsInserted,
                   &rig.panel(), [&] {
                     auto geometry = panel_geometry();
                     geometry.pane_heights_px = {100.0, 60.0};
                     rig.panel().setGeometry(geometry);
                   });
  QObject::connect(&rig.panel(), &app::ChartSurface::drawingChanged,
                   &rig.panel(), [&] {
                     deepest = std::max(deepest, ++publishing);
                     if (rig.chart.viewport()->at_full_span()) {
                       rig.chart.zoomAt(0.5, 0.5);
                       rig.panel().setHover(0.25);
                     }
                     --publishing;
                   });
  rig.chart.setVisible(2, true);
  rig.turn();
  CHECK(deepest == 1);
  // One turn for the pane, one for the answer to it.
  CHECK(rig.panel().take_costs().drawings == 2);
  CHECK(rig.panel().drawing()->panes.at(1).height_px == 60.0);
  CHECK_FALSE(rig.panel().window().at_full_span);
  CHECK(rig.panel().cursor().shown);
}

TEST_CASE("content replaced from a slot shows whole in the next turn",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));
  bool replaced = false;
  QObject::connect(rig.panel().ticks(), &QAbstractItemModel::dataChanged,
                   &rig.panel(), [&] {
                     if (not std::exchange(replaced, true)) {
                       rig.chart.set_content({}, app::Reset{});
                     }
                   });
  rig.chart.zoomAt(0.4, 0.5);
  rig.turn();
  CHECK(replaced);
  CHECK(rig.panel().panes()->rowCount({}) == 0);
  CHECK(rig.panel().lines(0).isEmpty());
  CHECK_FALSE(rig.panel().drawing());
}

// ---- Panes ----

TEST_CASE("one pane per axis, of the shown series",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));
  REQUIRE(rig.panel().panes()->rowCount({}) == 1);
  CHECK(rig.pane(0, Pane::TitleRole) == QStringLiteral("Water level"));
  CHECK(rig.pane(0, Pane::UnitRole) == QStringLiteral("m above MLLW"));
  const auto series =
      rig.pane(0, Pane::SeriesRole).value<QList<app::PaneSeries>>();
  REQUIRE(series.size() == 2);
  CHECK(series.at(0) == app::PaneSeries{.index = 0,
                                        .swatch = 0,
                                        .letter = {},
                                        .observed = true,
                                        .predicted = false});
  CHECK(series.at(1) == app::PaneSeries{.index = 1,
                                        .swatch = 1,
                                        .letter = {},
                                        .observed = false,
                                        .predicted = true});

  ModelMirror mirror{*rig.panel().panes()};
  rig.chart.setVisible(2, true);
  rig.turn();
  CHECK(mirror.inserted == 1);
  CHECK(mirror.cells == 0);
  CHECK(mirror.matches());
  CHECK(rig.pane(1, Pane::TitleRole) == QStringLiteral("Residual"));
  CHECK(rig.pane(1, Pane::UnitRole) == QStringLiteral("m"));
  CHECK(rig.panel().lines(2).size() == 1);

  // Hiding one of two series keeps its pane, which draws the other.
  mirror.forget();
  rig.chart.setVisible(0, false);
  rig.turn();
  CHECK(mirror.removed == 0);
  CHECK(rig.pane(0, Pane::SeriesRole).value<QList<app::PaneSeries>>().size() ==
        1);
  CHECK(rig.panel().lines(0).isEmpty());

  // Without its last one the first pane goes, and only that row does.
  mirror.forget();
  const auto* const residual_ticks = &rig.value_ticks(1);
  rig.chart.setVisible(1, false);
  rig.turn();
  CHECK(mirror.removed == 1);
  CHECK(mirror.inserted == 0);
  CHECK(mirror.matches());
  CHECK(rig.pane(0, Pane::TitleRole) == QStringLiteral("Residual"));
  CHECK(&rig.value_ticks(0) == residual_ticks);
}

TEST_CASE("every series hidden leaves the time axis and no pane",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));
  rig.panel().setHover(0.5);
  rig.chart.setVisible(0, false);
  rig.chart.setVisible(1, false);
  rig.turn();
  CHECK(rig.panel().panes()->rowCount({}) == 0);
  CHECK(rig.panel().ticks()->rowCount({}) > 0);
  CHECK(rig.panel().cursor().shown);
  CHECK(rig.values() == QStringList{{}, {}, {}});
  CHECK(rig.row(0, Row::VisibleRole) == false);
  // The keyboard has nothing to step along.
  rig.panel().clearCursor();
  rig.panel().stepCursor(1);
  rig.turn();
  CHECK_FALSE(rig.panel().cursor().shown);
}

TEST_CASE("the panel shows three panes and names the rest",
          "[app][chart][chart_surface]") {
  using core::Quantity;
  const auto other = [](Quantity q, core::Unit unit) {
    return SeriesSpec{
        .role = view::SeriesRole::other, .quantity = q, .unit = unit};
  };
  Rig rig;
  rig.chart.expanded()->setActive(true);
  rig.show(content_from(
      {other(Quantity::water_level, core::LengthUnit::meter),
       other(Quantity::air_temperature, core::TemperatureUnit::celsius),
       other(Quantity::air_pressure, core::PressureUnit::millibar),
       other(Quantity::wind_direction, core::degree())}));
  CHECK(rig.panel().panes()->rowCount({}) == 3);
  CHECK(rig.panel().omittedPanes() ==
        QStringList{QStringLiteral("Wind direction (from)")});
  CHECK(rig.panel().lines(3).isEmpty());
  // Not drawn here, so not in the card; still visible in the legend.
  CHECK(rig.row(3, Row::VisibleRole) == true);
  CHECK(rig.row(3, Row::DrawnRole) == false);

  CHECK(rig.chart.expanded()->panes()->rowCount({}) == 4);
  CHECK(rig.chart.expanded()->omittedPanes().isEmpty());
}

TEST_CASE("each surface has its own layout of the panes",
          "[app][chart][chart_surface]") {
  Rig rig;
  app::ChartSurface& expanded = *rig.chart.expanded();
  auto geometry = panel_geometry();
  geometry.overview_width_px = 400.0;
  expanded.setGeometry(geometry);
  expanded.setActive(true);
  // Two stations' water levels and one's prediction.
  rig.show(content_of({chart_series(gauge_specs()[0], station("8729840")),
                       chart_series(gauge_specs()[0], station("8735180")),
                       chart_series(gauge_specs()[1], station("8735180"))}));
  static_cast<void>(expanded.take_costs());
  CHECK_FALSE(expanded.stacked());
  CHECK(expanded.panes()->rowCount({}) == 1);

  const SignalCount stacked{expanded, &app::ChartSurface::stackedChanged};
  ModelMirror mirror{*expanded.panes()};
  expanded.setStacked(true);
  expanded.setStacked(true);
  rig.turn();
  CHECK(stacked.count == 1);
  CHECK(expanded.panes()->rowCount({}) == 2);
  CHECK(mirror.matches());
  CHECK(rig.panel().panes()->rowCount({}) == 1);
  // The overview keeps every station, and is not computed again.
  CHECK(expanded.overview_lines(0).size() == 1);
  CHECK(expanded.overview_lines(1).size() == 1);
  CHECK(expanded.take_costs().overviews == 0);

  expanded.setStacked(false);
  rig.turn();
  CHECK(expanded.panes()->rowCount({}) == 1);
  CHECK(mirror.matches());
}

TEST_CASE("panes come before the first geometry, lines after it",
          "[app][chart][chart_surface]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  app::ChartSurface& panel = *chart.panel();
  panel.setActive(true);
  chart.set_content(content_from(gauge_specs()), app::Reset{});
  time.advance(0ms);
  // QML needs the panes to lay out the plot whose width it then reports.
  CHECK(panel.panes()->rowCount({}) == 1);
  CHECK(panel.lines(0).isEmpty());
  CHECK(panel.ticks()->rowCount({}) == 0);
  panel.setHover(0.5);
  time.advance(0ms);
  CHECK_FALSE(panel.cursor().shown);

  panel.setGeometry(panel_geometry());
  time.advance(0ms);
  CHECK(panel.lines(0).size() == 1);
  CHECK(panel.ticks()->rowCount({}) > 0);
}

TEST_CASE("value ticks change in place under a pan",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));
  rig.chart.zoomAt(0.5, 0.25);
  rig.turn();
  ModelMirror ticks{*rig.panel().ticks()};
  ModelMirror values{rig.value_ticks(0)};
  ModelMirror panes{*rig.panel().panes()};
  int most = 0;
  for (int i = 0; i < 30; ++i) {
    ticks.forget();
    rig.chart.panBy(0.02);
    rig.turn();
    most = std::max(most, ticks.inserted + ticks.removed);
    CHECK(ticks.matches());
    CHECK(values.matches());
  }
  CHECK(most <= 1);  // delegates stay
  CHECK(ticks.resets + values.resets + panes.resets == 0);
  CHECK(panes.inserted + panes.removed == 0);
}

TEST_CASE("the zero of a pane of differences is marked",
          "[app][chart][chart_surface]") {
  Rig rig;
  auto residual = gauge_specs()[2];
  residual.sample = values({-0.2, 0.1, 0.2});
  residual.count = 3;
  auto observed = gauge_specs()[0];
  observed.sample = residual.sample;
  observed.count = 3;
  rig.show(content_from({observed, residual}));
  rig.chart.setVisible(1, true);
  rig.turn();
  const auto zero_lines = [&rig](int pane) {
    return texts(rig.value_ticks(pane), app::ValueTickListModel::ZeroLineRole)
        .count(QStringLiteral("true"));
  };
  CHECK(zero_lines(0) == 0);  // a level's zero is its datum, a line like any
  CHECK(zero_lines(1) == 1);
}

TEST_CASE("an empty pane keeps its last range", "[app][chart][chart_surface]") {
  // Observed for an hour, then nothing to the end of the day.
  Rig rig;
  rig.show(content_from(
      {{.count = 11, .sample = values({5, 6, 7, 8, 9, 10, 9, 8, 7, 6, 5})}},
      range(t0, t0 + 24h)));
  const double high = rig.pane(0, Pane::MaxValueRole).toDouble();
  CHECK(high == Approx(10.25));
  rig.chart.zoomAt(1.0, 0.25);
  rig.turn();
  // The zoom pill's room raises the maximum; the range is the last one.
  CHECK(rig.pane(0, Pane::MinValueRole).toDouble() == Approx(4.75));
  CHECK(rig.panel().drawing()->panes.front().fitted.max() == Approx(10.25));

  // Not another content's: that starts at [0, 1].
  rig.show(content_from({{.count = 1, .sample = values({missing})}},
                        range(t0, t0 + 24h)));
  CHECK(rig.pane(0, Pane::MaxValueRole).toDouble() == 1.0);
}

TEST_CASE("the first pane leaves room for the pill and for Now",
          "[app][chart][chart_surface]") {
  const auto free_px = [](Rig& rig, std::size_t pane) {
    const app::PaneDrawing& p = rig.panel().drawing()->panes.at(pane);
    return (1.0 - p.range.fraction_of(p.fitted.max())) * p.height_px;
  };
  auto specs = gauge_specs();
  Rig rig{t0 + 24h};
  rig.show(content_from(specs, range(t0, t0 + 120h)));
  rig.chart.setVisible(2, true);
  rig.turn();
  CHECK(free_px(rig, 0) == Approx(16.0));  // "Now"
  CHECK(free_px(rig, 1) == Approx(0.0).margin(1e-9));
  rig.chart.zoomAt(0.9, 0.2);
  rig.turn();
  CHECK_FALSE(rig.panel().now().shown);
  CHECK(free_px(rig, 0) == Approx(34.0));  // the pill, wherever now is

  Rig past;
  past.show(content_from(specs));
  CHECK(free_px(past, 0) == Approx(0.0).margin(1e-9));
}

// ---- Content at the edges ----

TEST_CASE("an empty chart draws nothing", "[app][chart][chart_surface]") {
  Rig rig;
  rig.panel().setHover(0.5);
  rig.turn();
  CHECK_FALSE(rig.panel().drawing());
  CHECK(rig.panel().panes()->rowCount({}) == 0);
  CHECK(rig.panel().readout()->rowCount({}) == 0);
  CHECK_FALSE(rig.panel().cursor().shown);
  CHECK(rig.panel().lines(0).isEmpty());
  CHECK(rig.panel().lines(-1).isEmpty());
  CHECK(rig.panel().markers(7).isEmpty());
  // Series without a sample and without a request: rows, and no window.
  rig.show(content_from({{.count = 0}}));
  CHECK_FALSE(rig.panel().drawing());
  CHECK(rig.panel().readout()->rowCount({}) == 1);
  CHECK(rig.panel().panes()->rowCount({}) == 0);
}

TEST_CASE("one sample is a marker", "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from({{.count = 1, .sample = values({2.5})}}));
  CHECK(rig.panel().lines(0).isEmpty());
  REQUIRE(rig.panel().markers(0).size() == 1);
  CHECK(rig.panel().markers(0).front().y() == 2.5);
  // The keyboard finds it, and stays on it.
  rig.panel().stepCursor(1);
  rig.panel().stepCursor(1);
  rig.turn();
  CHECK(rig.panel().cursor().shown);
  CHECK(rig.row(0, Row::StateRole) == Row::Value);
}

TEST_CASE("a series all Missing has a pane, no line, and says Missing",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from({{.count = 5, .sample = [](std::size_t) {
                            return core::Sample{core::Missing{}};
                          }}}));
  CHECK(rig.panel().panes()->rowCount({}) == 1);
  CHECK(rig.pane(0, Pane::EmptyTextRole) == QString{});  // all in the past
  CHECK(rig.panel().lines(0).isEmpty());
  CHECK(rig.panel().markers(0).isEmpty());
  rig.panel().stepCursor(0);
  rig.turn();
  CHECK(rig.values() == QStringList{QStringLiteral("Missing")});
  // Between two samples as well: they have a step, though no line has.
  rig.panel().setHover(0.35);
  rig.turn();
  CHECK(rig.values() == QStringList{QStringLiteral("Missing")});
}

// ---- The readout ----

TEST_CASE("the readout says what is under the crosshair",
          "[app][chart][chart_surface]") {
  // Hourly: a value, Missing, Dry, a value, then nothing for six hours.
  const SampleAt sample = [](std::size_t i) -> core::Sample {
    if (i == 1) {
      return core::Missing{};
    }
    if (i == 2) {
      return core::Dry{};
    }
    return core::finite_or_missing(0.25 * static_cast<double>(i + 1));
  };
  Rig rig;
  rig.show(content_from({{.step = 1h, .count = 4, .sample = sample}},
                        range(t0, t0 + 10h)));
  const auto read = [&rig](core::Time::duration at) {
    rig.panel().setHover(
        static_cast<double>(at.count()) /
        static_cast<double>(core::Time::duration{10h}.count()));
    rig.turn();
    return rig.row(0, Row::TextRole).toString();
  };
  CHECK(read(10min) == QStringLiteral("0.25 m"));
  CHECK(rig.row(0, Row::DotShownRole) == true);
  // The dot stands on the sample, not under the pointer.
  CHECK(rig.row(0, Row::DotXRole).toDouble() == 0.0);
  CHECK(rig.row(0, Row::DotPaneRole) == 0);
  // Never the neighbour's value inside an outage.
  CHECK(read(60min) == QStringLiteral("Missing"));
  CHECK(rig.row(0, Row::StateRole) == Row::Missing);
  CHECK(rig.row(0, Row::DotShownRole) == false);
  CHECK(read(85min) == QStringLiteral("Missing"));
  CHECK(read(125min) == QStringLiteral("Dry"));
  CHECK(rig.row(0, Row::StateRole) == Row::Dry);
  CHECK(rig.panel().cursor().description ==
        QStringLiteral("Dec 19, 02:05 CST: Observed dry"));
  CHECK(read(3h + 30min) == QStringLiteral("1.00 m"));
  // More than half a step past the last sample.
  CHECK(read(3h + 32min) == QStringLiteral("—"));
  CHECK(rig.row(0, Row::StateRole) == Row::NoSample);
  CHECK(rig.panel().cursor().time_text == QStringLiteral("Dec 19, 03:32 CST"));
  CHECK(rig.panel().cursor().description ==
        QStringLiteral("Dec 19, 03:32 CST: Observed no value"));

  rig.panel().clearHover();
  rig.turn();
  CHECK_FALSE(rig.panel().cursor().shown);
  CHECK(rig.values() == QStringList{QString{}});
  CHECK(rig.row(0, Row::StateRole) == Row::NoCursor);
}

TEST_CASE("after now an observation is not missing, it is yet to come",
          "[app][chart][chart_surface]") {
  // A provider that sends empty rows to the end of the range.
  auto specs = gauge_specs();
  for (auto& spec : specs) {
    spec.step = 1h;
    spec.count = 10;
    if (spec.role != view::SeriesRole::predicted) {
      spec.sample = values({1, 1, 1, missing, missing, missing, missing,
                            missing, missing, missing});
    }
  }
  Rig rig{t0 + 4h + 30min};
  rig.show(content_from(specs));
  rig.chart.setVisible(2, true);
  const auto at = [&rig](core::Time::duration d) {
    rig.panel().setHover(rig.chart.viewport()->fraction_of(t0 + d));
    rig.turn();
    return rig.values();
  };
  const auto before = at(4h);
  CHECK(before.at(0) == QStringLiteral("Missing"));
  CHECK(before.at(2) == QStringLiteral("Missing"));
  const auto after = at(6h);
  CHECK(after.at(0) == QStringLiteral("—"));
  CHECK(after.at(1).endsWith(QStringLiteral(" m")));
  CHECK(after.at(2) == QStringLiteral("—"));
}

TEST_CASE("values of one unit line up, whatever their panes",
          "[app][chart][chart_surface]") {
  auto specs = gauge_specs();
  for (auto& spec : specs) {
    spec.count = 3;
  }
  specs[0].sample = values({0.448, 9.0, 1.0});
  specs[1].sample = values({0.330, 9.0, 1.0});
  specs[2].sample = values({0.118, 0.1, 0.1});
  Rig rig;
  rig.show(content_from(specs));
  rig.panel().setHover(0.0);
  rig.turn();
  const QString alone = rig.values().at(0);
  rig.chart.setVisible(2, true);
  rig.turn();
  const auto values = rig.values();
  // The residual's axis is finer than the levels', and all follow it.
  CHECK(values.at(0).size() > alone.size());
  CHECK(values.at(0).size() == values.at(1).size());
  CHECK(values.at(1).size() == values.at(2).size());
}

// ---- The keyboard ----

TEST_CASE("the keyboard steps the primary series' samples",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(
      {{.step = 1h,
        .count = 11,
        .sample = values({0, 1, 2, 3, missing, 5, 6, 7, 8, 9, 10})}},
      range(t0, t0 + 10h + 1ms)));
  const auto time_text = [&rig] {
    rig.turn();
    return rig.panel().cursor().time_text;
  };
  // The first press only shows it, in the middle.
  rig.panel().stepCursor(1);
  CHECK(time_text() == QStringLiteral("Dec 19, 05:00 CST"));
  CHECK(rig.panel().cursor().keyed);
  CHECK(rig.panel().cursor().description ==
        QStringLiteral("Dec 19, 05:00 CST: Observed 5.0 m"));
  // It stops on a Missing sample, and says so.
  rig.panel().stepCursor(-1);
  CHECK(time_text() == QStringLiteral("Dec 19, 04:00 CST"));
  CHECK(rig.values() == QStringList{QStringLiteral("Missing")});
  CHECK(rig.panel().cursor().description ==
        QStringLiteral("Dec 19, 04:00 CST: Observed missing"));
  // By a tick of the axis: 2 hours... whatever it is, more than a sample.
  rig.panel().stepCursorByTick(1);
  CHECK(time_text() > QStringLiteral("Dec 19, 05:00 CST"));
  rig.panel().stepCursor(-100);
  CHECK(time_text() == QStringLiteral("Dec 19, 00:00 CST"));

  // The pointer takes it, and leaving does not give it back.
  rig.panel().setHover(0.75);
  rig.turn();
  CHECK_FALSE(rig.panel().cursor().keyed);
  // From the pointer the keyboard goes on from where it is.
  rig.panel().stepCursor(1);
  CHECK(time_text() == QStringLiteral("Dec 19, 08:00 CST"));
  rig.panel().clearHover();
  rig.turn();
  CHECK(rig.panel().cursor().shown);
  rig.panel().clearCursor();
  rig.turn();
  CHECK_FALSE(rig.panel().cursor().shown);
}

TEST_CASE("the keyboard steps by days and months where the axis does",
          "[app][chart][chart_surface]") {
  const auto days_a_tick = [](std::size_t days) {
    Rig rig;
    rig.show(content_from({{.step = 24h, .count = days}}));
    rig.panel().stepCursor(1);
    rig.turn();
    const double from = rig.panel().cursor().x;
    rig.panel().stepCursorByTick(1);
    rig.turn();
    return std::pair{rig.panel().drawing()->step.value(),
                     std::lround((rig.panel().cursor().x - from) / 440.0 *
                                 static_cast<double>(days - 1))};
  };
  const auto [by_days, moved_days] = days_a_tick(41);
  REQUIRE(std::holds_alternative<view::DayStep>(by_days));
  CHECK(moved_days == std::get<view::DayStep>(by_days).count);
  const auto [by_months, moved_a_month] = days_a_tick(401);
  REQUIRE(std::holds_alternative<view::MonthStep>(by_months));
  // A month is a twelfth of a year.
  CHECK(moved_a_month ==
        std::lround(30.44 * std::get<view::MonthStep>(by_months).count));
}

TEST_CASE("a step out of the window takes the window along",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(
      content_from({{.step = 1h, .count = 101}}, range(t0, t0 + 100h + 1ms)));
  rig.chart.zoomAt(0.0, 0.1);
  rig.turn();
  static_cast<void>(rig.panel().take_costs());
  const QString described = rig.chart.description();
  for (int i = 0; i < 7; ++i) {
    rig.panel().stepCursor(1);  // from the middle, 5 h, to 11 h
  }
  rig.turn();
  CHECK(rig.panel().cursor().shown);
  CHECK(rig.panel().cursor().time_text == QStringLiteral("Dec 19, 11:00 CST"));
  CHECK(rig.panel().window().start_ms >
        static_cast<double>(t0.time_since_epoch().count()));
  // Lines, ticks and crosshair moved in one frame.
  CHECK(rig.panel().take_costs().drawings == 1);
  // The keyboard's move is described at once, not once it has settled.
  CHECK(rig.chart.description() != described);
}

TEST_CASE("content replaced under a keyboard crosshair",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from({{.count = 241}}));  // a day of 6 minutes
  rig.panel().stepCursor(1);
  rig.panel().stepCursor(100);
  rig.turn();
  REQUIRE(rig.panel().cursor().time_text ==
          QStringLiteral("Dec 19, 22:00 CST"));

  SECTION("by a shorter series: at its nearest sample") {
    rig.show(content_from({{.step = 1h, .count = 5}}, range(t0, t0 + 24h)),
             app::Keep{});
    CHECK(rig.panel().cursor().shown);
    CHECK(rig.panel().cursor().time_text ==
          QStringLiteral("Dec 19, 04:00 CST"));
    CHECK(rig.row(0, Row::StateRole) == Row::Value);
  }
  SECTION("by another cadence: on a sample again") {
    rig.show(content_from({{.step = 25min, .count = 58}}), app::Keep{});
    CHECK(rig.row(0, Row::StateRole) == Row::Value);
    CHECK(rig.row(0, Row::DotXRole).toDouble() ==
          Approx(rig.panel().cursor().x));
  }
  SECTION("by nothing: no crosshair, and none when a series comes back") {
    rig.show({});
    CHECK_FALSE(rig.panel().cursor().shown);
    rig.show(content_from({{.count = 241}}));
    CHECK_FALSE(rig.panel().cursor().shown);
  }
}

TEST_CASE("content replaced under the pointer", "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from({{.count = 241}}));
  rig.panel().setHover(0.5);
  rig.turn();
  const double x = rig.panel().cursor().x;
  // Another station, far away in time: the crosshair stays under the
  // pointer and reads the new series.
  rig.show(content_from({{.begin = t0 - 2400h, .count = 241}}));
  CHECK(rig.panel().cursor().shown);
  CHECK(rig.panel().cursor().x == Approx(x).margin(0.01));
  CHECK(rig.row(0, Row::StateRole) == Row::Value);
}

TEST_CASE("a hover of any number is on the plot",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from({{.count = 241}}));
  rig.panel().setHover(7.0);
  rig.turn();
  CHECK(rig.panel().cursor().x == 440.0);
  rig.panel().setHover(-7.0);
  rig.turn();
  CHECK(rig.panel().cursor().x == 0.0);
  rig.panel().setHover(std::numeric_limits<double>::quiet_NaN());
  rig.turn();
  CHECK_FALSE(rig.panel().cursor().shown);
}

// ---- Now ----

TEST_CASE("the line at now moves with the minutes, inside the window only",
          "[app][chart][chart_surface]") {
  Rig rig{t0 + 12h};
  rig.show(content_from(gauge_specs(), range(t0, t0 + 96h)));
  CHECK(rig.panel().now().shown);
  CHECK(rig.panel().now().x == Approx(55.0));
  const SignalCount drawings{rig.panel(), &app::ChartSurface::drawingChanged};
  const SignalCount cursors{rig.panel(), &app::ChartSurface::cursorChanged};
  const SignalCount nows{rig.panel(), &app::ChartSurface::nowChanged};
  rig.panel().stepCursor(1);
  rig.turn();
  CHECK(cursors.count == 1);
  CHECK(nows.count == 0);
  rig.time.advance(24h);
  CHECK(rig.panel().now().x == Approx(165.0));
  CHECK(drawings.count == 0);  // level 2
  CHECK(nows.count > 0);
  // The crosshair is where it was: nothing to announce again.
  CHECK(cursors.count == 1);
  CHECK(rig.panel().take_costs().drawings == 0);

  // Zoomed away from it.
  rig.chart.zoomAt(1.0, 0.25);
  rig.turn();
  CHECK_FALSE(rig.panel().now().shown);
}

TEST_CASE("now leaving the window gives its room back",
          "[app][chart][chart_surface]") {
  Rig rig{t0 + 71h};
  rig.show(content_from(gauge_specs(), range(t0, t0 + 72h)));
  const app::PaneDrawing& pane = rig.panel().drawing()->panes.front();
  CHECK(pane.range != pane.fitted);
  rig.time.advance(61min);
  CHECK_FALSE(rig.panel().now().shown);
  CHECK(rig.panel().take_costs().drawings == 1);
  CHECK(rig.panel().drawing()->panes.front().range ==
        rig.panel().drawing()->panes.front().fitted);
}

TEST_CASE("a pane with nothing observed yet says so",
          "[app][chart][chart_surface]") {
  auto specs = gauge_specs();
  specs[1].count = 1440;  // the prediction runs on for three days
  Rig rig{t0 + 72h};
  rig.show(content_from(specs));
  rig.chart.setVisible(2, true);
  rig.turn();
  CHECK(rig.pane(1, Pane::EmptyTextRole) == QString{});
  rig.chart.zoomAt(1.0, 0.25);
  rig.turn();
  CHECK(rig.pane(0, Pane::EmptyTextRole) == QString{});  // the prediction
  CHECK(rig.pane(1, Pane::EmptyTextRole) ==
        QStringLiteral("No observations yet"));
}

// ---- The overview ----

TEST_CASE("the overview follows content, visibility and width only",
          "[app][chart][chart_surface]") {
  Rig rig;
  app::ChartSurface& expanded = *rig.chart.expanded();
  auto geometry = panel_geometry();
  geometry.overview_width_px = 400.0;
  expanded.setGeometry(geometry);
  expanded.setActive(true);
  rig.show(content_from(gauge_specs()));
  CHECK(expanded.take_costs().overviews == 1);
  REQUIRE(expanded.overview_lines(0).size() == 1);
  CHECK(expanded.overview_lines(1).size() == 1);
  CHECK(expanded.overview_lines(2).isEmpty());  // hidden, and another axis
  const double first = expanded.overview_lines(0).front().front().x();

  const SignalCount changed{expanded, &app::ChartSurface::overviewChanged};
  rig.chart.zoomAt(0.5, 0.5);
  expanded.setHover(0.5);
  rig.turn();
  CHECK(expanded.take_costs().overviews == 0);
  CHECK(changed.count == 0);
  CHECK(expanded.overview_lines(0).front().front().x() == first);

  rig.chart.setVisible(1, false);
  rig.turn();
  CHECK(changed.count == 1);
  CHECK(expanded.overview_lines(1).isEmpty());
  geometry.pane_heights_px = {200.0};
  expanded.setGeometry(geometry);
  rig.turn();
  CHECK(changed.count == 1);
  geometry.overview_width_px = 300.0;
  expanded.setGeometry(geometry);
  rig.turn();
  CHECK(changed.count == 2);
}
