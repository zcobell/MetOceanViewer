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
#include <catch2/generators/catch_generators.hpp>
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
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/timer.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/line_style.hpp"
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

  [[nodiscard]] app::ChartSurface& panel() const { return *chart.panel(); }
  /// What the panel shows: there is something.
  [[nodiscard]] app::Drawing drawing() const {
    return mov::test::must(panel().drawing());
  }
  /// Turns of the event loop until nothing is due: two when a slot on the
  /// first one's frame gives an input.
  void turn() { time.advance(0ms); }
  /// Sets the content, shows it, and forgets what that cost the panel.
  void show(app::ChartContent content,
            const app::ContentPolicy& policy = app::Reset{}) {
    chart.set_content(std::move(content), policy);
    turn();
    static_cast<void>(panel().take_costs());
  }
  /// The same with the window and the visibility as they are (show_next).
  void show_more(app::ChartContent content) {
    show_next(chart, std::move(content));
    turn();
    static_cast<void>(panel().take_costs());
  }

  [[nodiscard]] QVariant pane(int row, int role) const {
    return panel().panes()->data(panel().panes()->index(row), role);
  }
  [[nodiscard]] QVariant row(int series, int role) const {
    return panel().readout()->data(panel().readout()->index(series), role);
  }
  [[nodiscard]] QStringList values() const {
    QStringList out;
    for (int i = 0; i < panel().readout()->rowCount({}); ++i) {
      out << row(i, Row::TextRole).toString();
    }
    return out;
  }
  [[nodiscard]] app::ValueTickListModel& value_ticks(int row) const {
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
  rig.chart.setVisible(gauge::residual, true);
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
  // And none on the turns after: a zero timer of our own fires twice.
  int turns = 0;
  const auto own = timers.make_timer([&turns] { ++turns; });
  for (int turn = 1; turn <= 2; ++turn) {
    own->start(0ms);
    REQUIRE(mov::test::drive_until([&] { return turns == turn; }, 5s));
  }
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

TEST_CASE("a surface that goes inactive drops its crosshair",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));
  app::ChartSurface& panel = rig.panel();
  const bool keyed = GENERATE(true, false);
  CAPTURE(keyed);
  if (keyed) {
    panel.stepCursor(1);
  } else {
    panel.setHover(0.5);
  }
  rig.turn();
  REQUIRE(panel.cursor().shown);
  REQUIRE(panel.cursor().keyed == keyed);
  panel.setActive(false);
  panel.setActive(true);
  rig.turn();
  CHECK_FALSE(panel.cursor().shown);
  CHECK_FALSE(panel.keyed().has_value());
  // The same place again is a new crosshair.
  panel.setHover(0.5);
  rig.turn();
  CHECK(panel.cursor().shown);
}

// ---- One frame, one window ----

TEST_CASE("a surface hidden as its chart is cleared lets go of its frame",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));
  REQUIRE(rig.panel().panes()->rowCount({}) > 0);

  SECTION("cleared, then hidden in the same turn") {
    rig.chart.set_content({}, app::Reset{});
    rig.panel().setActive(false);
    // The old frame still, until the turn.
    REQUIRE(rig.panel().drawing().has_value());
  }
  SECTION("hidden, then cleared") {
    rig.panel().setActive(false);
    rig.turn();
    REQUIRE(rig.panel().drawing().has_value());  // for when it is shown again
    rig.chart.set_content({}, app::Reset{});
  }
  rig.turn();
  CHECK_FALSE(rig.panel().drawing().has_value());
  CHECK(rig.panel().panes()->rowCount({}) == 0);
  CHECK(rig.panel().lines(0).isEmpty());
  CHECK(rig.panel().take_costs().drawings == 1);

  // Hidden and empty, it computes nothing for the next content.
  rig.chart.set_content(content_from(gauge_specs()), app::Reset{});
  rig.turn();
  CHECK(rig.panel().take_costs().readouts == 0);
}

TEST_CASE("a hidden surface cleared and filled again in one turn waits",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));
  rig.panel().setActive(false);
  rig.chart.set_content({}, app::Reset{});
  rig.chart.set_content(content_from({gauge_specs()[0]}), app::Reset{});
  rig.turn();
  CHECK(rig.panel().take_costs().readouts == 0);
  rig.panel().setActive(true);
  rig.turn();
  CHECK(rig.panel().take_costs().drawings == 1);
  CHECK(rig.panel().readout()->rowCount({}) == 1);
}

TEST_CASE("a slot never sees half a frame", "[app][chart][chart_surface]") {
  // The expanded chart, which has an overview too.
  Rig rig{t0 + 24h};
  rig.panel().setActive(false);
  app::ChartSurface& surface = *rig.chart.expanded();
  surface.setGeometry(expanded_geometry());
  surface.setActive(true);
  rig.show(content_from(gauge_specs(), range(t0, t0 + 120h)));
  surface.setHover(0.4);
  rig.chart.setVisible(gauge::residual, true);
  rig.turn();
  REQUIRE_FALSE(surface.overview_lines(gauge::observed).isEmpty());

  const auto check_turn = [&](auto change) {
    const FrameWatch watch{surface};
    const QString before = frame_text(surface);
    change();
    rig.turn();
    CHECK(frame_text(surface) != before);
    CHECK(watch.looks() > 0);
    CHECK(watch.only_whole_frames());
  };
  SECTION("zoom") {
    check_turn([&] { rig.chart.zoomAt(0.3, 0.2); });
  }
  SECTION("a pane goes") {
    check_turn([&] { rig.chart.setVisible(gauge::residual, false); });
  }
  SECTION("the first pane goes") {
    check_turn([&] {
      rig.chart.setVisible(gauge::observed, false);
      rig.chart.setVisible(gauge::predicted, false);
    });
  }
  SECTION("a pane comes back") {
    rig.chart.setVisible(gauge::residual, false);
    rig.turn();
    check_turn([&] { rig.chart.setVisible(gauge::residual, true); });
  }
  SECTION("content with fewer series") {
    check_turn([&] {
      rig.chart.set_content(content_from({gauge_specs()[gauge::predicted]}),
                            app::Reset{});
    });
  }
  SECTION("content with more series, narrower") {
    auto geometry = expanded_geometry();
    geometry.width_px = 200.0;
    geometry.overview_width_px = 180.0;
    auto specs = gauge_specs();
    specs.push_back({.role = view::SeriesRole::other,
                     .quantity = core::Quantity::air_temperature,
                     .unit = core::TemperatureUnit::celsius});
    check_turn([&] {
      show_next(rig.chart, content_from(specs));
      surface.setGeometry(geometry);
    });
  }
  SECTION("content with a repeated hour") {
    // Chicago's clocks go back on 1 November, 48 days before.
    check_turn([&] {
      rig.chart.set_content(content_from({{.begin = t0 - (49 * 24h)}}),
                            app::Reset{});
    });
    CHECK(surface.tickSamples().times.size() == 2);
  }
  SECTION("no content") {
    check_turn([&] { rig.chart.set_content({}, app::Reset{}); });
  }
  SECTION("the crosshair moves") {
    check_turn([&] { surface.setHover(0.7); });
  }
  SECTION("a minute passes") {
    check_turn([&] { rig.time.advance(1min); });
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
    rig.chart.setVisible(gauge::residual, true);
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
    rig.show(content_from(specs));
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
  const auto half =
      static_cast<double>((rig.drawing().viewport.time_at(0.5) - t0).count());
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
  // As QML answers a new pane with new heights, from inside the signal. The
  // timer started before the answer fires before the answer's own turn.
  std::vector<double> heights;
  int frames_before_answer = -1;
  const auto turn_between = rig.time.make_timer(
      [&] { frames_before_answer = static_cast<int>(heights.size()); });
  int publishing = 0;
  int deepest = 0;
  QObject::connect(rig.panel().panes(), &QAbstractItemModel::rowsInserted,
                   &rig.panel(), [&] {
                     auto geometry = panel_geometry();
                     geometry.pane_heights_px = {100.0, 60.0};
                     turn_between->start(0ms);
                     rig.panel().setGeometry(geometry);
                   });
  QObject::connect(&rig.panel(), &app::ChartSurface::drawingChanged,
                   &rig.panel(), [&] {
                     deepest = std::max(deepest, ++publishing);
                     heights.push_back(rig.drawing().panes.at(1).height_px);
                     if (rig.chart.viewport()->at_full_span()) {
                       rig.chart.zoomAt(0.5, 0.5);
                       rig.panel().setHover(0.25);
                     }
                     --publishing;
                   });
  rig.chart.setVisible(gauge::residual, true);
  rig.turn();
  CHECK(deepest == 1);
  CHECK(frames_before_answer == 1);
  CHECK(heights == std::vector{96.0, 60.0});
  CHECK_FALSE(rig.panel().window().at_full_span);
  CHECK(rig.panel().cursor().shown);
}

TEST_CASE("content replaced from a slot shows whole in the next turn",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));
  rig.panel().setHover(0.4);
  rig.turn();
  app::ChartSurface& panel = rig.panel();

  // The rest of the frame being published stays that frame.
  bool replaced = false;
  bool next_turn = false;
  const auto turn_between =
      rig.time.make_timer([&next_turn] { next_turn = true; });
  const auto replace = [&] {
    if (not std::exchange(replaced, true)) {
      turn_between->start(0ms);
      rig.chart.set_content({}, app::Reset{});
    }
  };
  std::vector<QString> rest;
  const auto look = [&] {
    if (replaced and not next_turn) {
      rest.push_back(frame_text(panel));
    }
  };
  using Model = QAbstractItemModel;
  SECTION("while the old frame stands") {
    REQUIRE(static_cast<bool>(QObject::connect(
        panel.panes(), &Model::rowsAboutToBeInserted, &panel, replace)));
  }
  SECTION("while the new one does") {
    REQUIRE(static_cast<bool>(QObject::connect(
        panel.readout(), &Model::dataChanged, &panel, replace)));
  }
  QObject::connect(panel.panes(), &Model::rowsInserted, &panel, look);
  QObject::connect(&panel, &app::ChartSurface::drawingChanged, &panel, look);
  rig.chart.setVisible(gauge::residual, true);
  rig.turn();
  REQUIRE(replaced);
  REQUIRE(rest.size() == 2);
  CHECK(rest[0] == rest[1]);
  CHECK(rest[0].contains(QStringLiteral("Residual")));

  CHECK(panel.panes()->rowCount({}) == 0);
  CHECK(panel.lines(0).isEmpty());
  CHECK_FALSE(panel.drawing());
}

TEST_CASE("a slot on one surface's frame changes both surfaces' next one",
          "[app][chart][chart_surface]") {
  Rig rig;
  app::ChartSurface& expanded = *rig.chart.expanded();
  expanded.setGeometry(panel_geometry());
  expanded.setActive(true);
  rig.show(content_from(gauge_specs()));
  static_cast<void>(expanded.take_costs());
  bool zoomed = false;
  QObject::connect(&rig.panel(), &app::ChartSurface::drawingChanged,
                   &rig.panel(), [&] {
                     if (not std::exchange(zoomed, true)) {
                       rig.chart.zoomAt(0.5, 0.5);
                     }
                   });
  rig.chart.zoomAt(0.5, 0.5);
  rig.turn();
  // The panel drew the first zoom, and then both drew the second.
  CHECK(rig.panel().take_costs().drawings == 2);
  CHECK(expanded.take_costs().drawings == 1);
  CHECK(rig.panel().window() == expanded.window());
}

TEST_CASE("a chart goes with its timers armed", "[app][chart][chart_surface]") {
  ManualTime time{t0 + 24h};
  int signals = 0;
  {
    app::Chart chart{time, time};
    chart.panel()->setGeometry(panel_geometry());
    chart.panel()->setActive(true);
    chart.set_content(content_from(gauge_specs(), range(t0, t0 + 96h)),
                      app::Reset{});
    chart.zoomAt(0.5, 0.5);
    const auto count = [&signals] { ++signals; };
    QObject::connect(chart.panel(), &app::ChartSurface::drawingChanged, count);
    QObject::connect(&chart, &app::Chart::descriptionChanged, count);
    QObject::connect(&chart, &app::Chart::nowChanged, count);
    // The frame, the settling description and the minute.
    REQUIRE(time.active_timers() == 3);
  }
  CHECK(time.active_timers() == 0);
  time.advance(1h);
  CHECK(signals == 0);
}

// ---- Panes ----

TEST_CASE("a pane's row stays while it has a series, and goes alone",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));
  REQUIRE(rig.panel().panes()->rowCount({}) == 1);
  CHECK(rig.pane(0, Pane::TitleRole) == QStringLiteral("Water level"));
  CHECK(rig.pane(0, Pane::UnitRole) == QStringLiteral("m above MLLW"));
  CHECK(rig.drawing().panes.front().series ==
        std::vector<std::size_t>{gauge::observed, gauge::predicted});

  ModelMirror mirror{*rig.panel().panes()};
  rig.chart.setVisible(gauge::residual, true);
  rig.turn();
  CHECK(mirror.inserted == 1);
  CHECK(mirror.cells == 0);
  CHECK(mirror.matches());
  CHECK(rig.pane(1, Pane::TitleRole) == QStringLiteral("Residual"));
  CHECK(rig.pane(0, Pane::LeadsContentRole) == true);
  CHECK(rig.pane(1, Pane::LeadsContentRole) == false);

  // Hiding one of two series keeps its pane, which draws the other.
  mirror.forget();
  rig.chart.setVisible(gauge::observed, false);
  rig.turn();
  CHECK(mirror.removed == 0);
  CHECK(rig.drawing().panes.front().series ==
        std::vector<std::size_t>{gauge::predicted});

  // Without its last one the first pane goes, and only that row does.
  mirror.forget();
  const auto* const residual_ticks = &rig.value_ticks(1);
  rig.chart.setVisible(gauge::predicted, false);
  rig.turn();
  CHECK(mirror.removed == 1);
  CHECK(mirror.inserted == 0);
  CHECK(mirror.matches());
  CHECK(rig.pane(0, Pane::TitleRole) == QStringLiteral("Residual"));
  CHECK(&rig.value_ticks(0) == residual_ticks);
  // At the top now, and still not what the content's first series is.
  CHECK(rig.pane(0, Pane::LeadsContentRole) == false);
}

// ---- Time labels ----

namespace {

[[nodiscard]] app::TimeLabelSizes sized(QList<double> widths_px,
                                        double now_width_px = 0.0) {
  return {.widths_px = std::move(widths_px),
          .gap_px = 8.0,
          .now_width_px = now_width_px};
}

}  // namespace

TEST_CASE("a surface places the time labels of its drawing",
          "[app][chart][chart_surface]") {
  Rig rig;
  CHECK(rig.panel().placeTimeLabels(sized({})).ticks.isEmpty());
  // Three days, the last sample on the last midnight.
  auto specs = gauge_specs();
  specs.resize(1);
  specs[0].count = 721;
  rig.show(content_from(specs));
  const qsizetype count = rig.panel().ticks()->rowCount({});
  REQUIRE(count >= 4);
  const auto places =
      rig.panel()
          .placeTimeLabels(
              {.widths_px = QList<double>(count, 40.0), .gap_px = 8.0})
          .ticks;
  REQUIRE(places.size() == count);
  CHECK(places.front() == app::TimeLabelPlace{.shown = true, .shift_px = 20.0});
  CHECK(places.at(1) == app::TimeLabelPlace{.shown = true, .shift_px = 0.0});
  // The window ends a moment after its last sample.
  CHECK(places.back().shown);
  CHECK(places.back().shift_px == Approx(-20.0).margin(0.001));
  // A label that was not measured has no place.
  const auto fewer = rig.panel().placeTimeLabels(sized({40.0})).ticks;
  REQUIRE(fewer.size() == count);
  CHECK(fewer.front().shown);
  CHECK_FALSE(fewer.at(1).shown);
}

TEST_CASE("a surface places the label Now among its time labels",
          "[app][chart][chart_surface]") {
  // Three days and one to come: now is at 330 of 440 px.
  Rig rig{t0 + 72h};
  rig.show(content_from(gauge_specs(), range(t0, t0 + 96h)));
  REQUIRE(rig.panel().now().x == Approx(330.0));
  const qsizetype count = rig.panel().ticks()->rowCount({});
  const QList<double> widths(count, 40.0);
  const auto alone = rig.panel().placeTimeLabels(sized(widths));
  CHECK_FALSE(alone.now.shown);

  // As wide as this it touches each label within 60 px.
  const auto with_now = rig.panel().placeTimeLabels(sized(widths, 64.0));
  CHECK(with_now.now == app::TimeLabelPlace{.shown = true, .shift_px = 0.0});
  REQUIRE(with_now.ticks.size() == count);
  int displaced = 0;
  for (int i = 0; i < count; ++i) {
    const double x =
        rig.panel()
            .ticks()
            ->data(rig.panel().ticks()->index(i), app::TimeTickListModel::XRole)
            .toDouble();
    const bool touched = std::abs(x - 330.0) < 60.0;
    displaced += touched ? 1 : 0;
    CHECK(with_now.ticks.at(i).shown ==
          (alone.ticks.at(i).shown and not touched));
  }
  CHECK(displaced > 0);

  // Not where now is out of the window.
  rig.chart.zoomAt(0.0, 0.25);
  rig.turn();
  CHECK_FALSE(
      rig.panel()
          .placeTimeLabels(sized(
              QList<double>(rig.panel().ticks()->rowCount({}), 40.0), 64.0))
          .now.shown);
}

TEST_CASE("the panel shows three panes and names the rest",
          "[app][chart][chart_surface]") {
  using core::Quantity;
  const auto other = [](Quantity q, core::Unit unit) {
    return SeriesSpec{.role = view::SeriesRole::other,
                      .quantity = q,
                      .unit = std::move(unit)};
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
  CHECK(rig.panel().drawnSeriesCount() == 3);

  CHECK(rig.chart.expanded()->panes()->rowCount({}) == 4);
  CHECK(rig.chart.expanded()->drawnSeriesCount() == 4);
  CHECK(rig.chart.expanded()->omittedPanes().isEmpty());
}

TEST_CASE("a pane goes with the last of its series that is shown",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));
  rig.chart.setVisible(gauge::residual, true);
  rig.turn();
  REQUIRE(rig.panel().panes()->rowCount({}) == 2);
  CHECK_FALSE(rig.panel().paneGoesWith(gauge::observed));
  CHECK_FALSE(rig.panel().paneGoesWith(gauge::predicted));
  CHECK(rig.panel().paneGoesWith(gauge::residual));
  rig.chart.setVisible(gauge::observed, false);
  rig.turn();
  CHECK(rig.panel().paneGoesWith(gauge::predicted));
  // Hidden already, or no series at all.
  CHECK_FALSE(rig.panel().paneGoesWith(gauge::observed));
  CHECK_FALSE(rig.panel().paneGoesWith(-1));
  CHECK_FALSE(rig.panel().paneGoesWith(3));
}

TEST_CASE("each surface has its own layout of the panes",
          "[app][chart][chart_surface]") {
  Rig rig;
  app::ChartSurface& expanded = *rig.chart.expanded();
  auto geometry = expanded_geometry();
  expanded.setGeometry(geometry);
  expanded.setActive(true);
  // Two stations' water levels and one's prediction.
  rig.show(content_of(
      {chart_series(gauge_specs()[gauge::observed], station("8729840")),
       chart_series(gauge_specs()[gauge::observed], station("8735180")),
       chart_series(gauge_specs()[gauge::predicted], station("8735180"))}));
  static_cast<void>(expanded.take_costs());
  CHECK_FALSE(expanded.stacked());
  CHECK(expanded.panes()->rowCount({}) == 1);

  const SignalCount stacked{expanded, &app::ChartSurface::stackedChanged};
  const ModelMirror mirror{*expanded.panes()};
  expanded.setStacked(true);
  expanded.setStacked(true);
  rig.turn();
  CHECK(stacked.count == 1);
  CHECK(expanded.panes()->rowCount({}) == 2);
  CHECK(mirror.matches());
  CHECK(rig.panel().panes()->rowCount({}) == 1);
  // The overview keeps every station, and is not computed again.
  CHECK(expanded.overview_lines(gauge::observed).size() == 1);
  CHECK(expanded.overview_lines(gauge::predicted).size() == 1);
  CHECK(expanded.take_costs().overviews == 0);

  expanded.setStacked(false);
  rig.turn();
  CHECK(expanded.panes()->rowCount({}) == 1);
  CHECK(mirror.matches());
}

TEST_CASE("a pan moves the ticks and rewrites none",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));
  // No whole number of tick steps wide: never one tick in and one out.
  rig.chart.zoomAt(0.5, 0.22);
  rig.turn();
  ModelMirror ticks{*rig.panel().ticks()};
  const ModelMirror values{rig.value_ticks(0)};
  const ModelMirror panes{*rig.panel().panes()};
  int came_or_went = 0;
  for (int i = 0; i < 30; ++i) {
    ticks.forget();
    rig.chart.panBy(0.02);
    rig.turn();
    const int rows = ticks.inserted + ticks.removed;
    came_or_went += rows;
    CHECK(rows <= 1);
    // Of the ticks that stay x alone changed, also when one leaves at the left.
    CHECK(ticks.cells == rig.panel().ticks()->rowCount({}) - ticks.inserted);
    CHECK(ticks.matches());
    CHECK(values.matches());
  }
  CHECK(came_or_went > 0);
  CHECK(ticks.resets + values.resets + panes.resets == 0);
  CHECK(panes.inserted + panes.removed == 0);
}

TEST_CASE("the time labels to measure follow the content, not the window",
          "[app][chart][chart_surface]") {
  // Clocks go back at 07:00 UTC on 1 November 2026.
  const core::Time change{
      std::chrono::sys_days{std::chrono::year{2026} / 11 / 1} + 7h};
  Rig rig;
  CHECK(rig.panel().tickSamples().times ==
        QStringList{QStringLiteral("00:00")});
  CHECK(rig.panel().tickSamples().days.size() == 12);
  const SignalCount changes{rig.panel(),
                            &app::ChartSurface::tickSamplesChanged};
  rig.show(content_from(gauge_specs()));
  CHECK(changes.count == 0);  // no repeated hour here either

  rig.show(content_from({{.begin = change - 36h}}));
  CHECK(changes.count == 1);
  const QStringList repeated{QStringLiteral("01:59 CDT"),
                             QStringLiteral("01:00 CST")};
  CHECK(rig.panel().tickSamples().times == repeated);

  // A pan across the change keeps them, and so the step.
  rig.chart.zoomAt(0.0, 0.25);
  rig.turn();
  const auto step = rig.drawing().step;
  REQUIRE(step.has_value());
  for (int i = 0; i < 12; ++i) {
    rig.chart.panBy(0.25);
    rig.turn();
    CHECK(rig.drawing().step == step);
  }
  CHECK(rig.panel().tickSamples().times == repeated);
  CHECK(changes.count == 1);

  rig.show({});
  CHECK(changes.count == 2);
  CHECK(rig.panel().tickSamples().times ==
        QStringList{QStringLiteral("00:00")});
}

TEST_CASE("each kind of time label has its own room",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));  // three days
  auto geometry = panel_geometry();
  geometry.time_labels = {.time_px = 41.0, .day_px = 46.0, .month_px = 100.0};
  rig.panel().setGeometry(geometry);
  rig.turn();
  CHECK(rig.drawing().step == view::TimeStep{view::ClockStep{12h}});
  geometry.time_labels.time_px = 113.0;  // "01:00 UTC-05:00"
  rig.panel().setGeometry(geometry);
  rig.turn();
  CHECK(rig.drawing().step == view::TimeStep{view::DayStep{1}});
  geometry.time_labels.month_px = -1.0;  // not measured
  rig.panel().setGeometry(geometry);
  rig.turn();
  CHECK_FALSE(rig.drawing().step.has_value());
}

TEST_CASE("an empty pane keeps its last range", "[app][chart][chart_surface]") {
  // Observed for an hour, then nothing to the end of the day.
  Rig rig;
  rig.show(content_from(
      {{.count = 11, .sample = values({5, 6, 7, 8, 9, 10, 9, 8, 7, 6, 5})}},
      range(t0, t0 + 24h)));
  const double high = rig.drawing().panes.at(0).range.max();
  CHECK(high == Approx(10.25));
  rig.chart.zoomAt(1.0, 0.25);
  rig.turn();
  // The zoom pill's room raises the maximum; the range is the last one.
  CHECK(rig.drawing().panes.at(0).range.min() == Approx(4.75));
  CHECK(rig.drawing().panes.front().fitted.max() == Approx(10.25));

  // Not another content's: that starts at [0, 1].
  rig.show(content_from({{.count = 1, .sample = values({missing})}},
                        range(t0, t0 + 24h)));
  CHECK(rig.drawing().panes.at(0).range.max() == 1.0);
}

TEST_CASE("the first pane leaves room for the pill and for Now",
          "[app][chart][chart_surface]") {
  const auto free_px = [](Rig& rig, std::size_t pane) {
    const app::PaneDrawing p = rig.drawing().panes.at(pane);
    return (1.0 - p.range.fraction_of(p.fitted.max())) * p.height_px;
  };
  auto specs = gauge_specs();
  Rig rig{t0 + 24h};
  rig.show(content_from(specs, range(t0, t0 + 120h)));
  rig.chart.setVisible(gauge::residual, true);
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

// ---- The keyboard ----

TEST_CASE("the keyboard's crosshair", "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(
      {{.step = 1h,
        .count = 11,
        .sample = values({0, 1, 2, 3, missing, 5, 6, 7, 8, 9, 10})}}));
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
  // By a tick of the axis, three hours.
  REQUIRE(rig.drawing().step == view::TimeStep{view::ClockStep{3h}});
  rig.panel().stepCursorByTick(1);
  CHECK(time_text() == QStringLiteral("Dec 19, 07:00 CST"));
  rig.panel().stepCursorByTick(-2);
  CHECK(time_text() == QStringLiteral("Dec 19, 01:00 CST"));
  rig.panel().stepCursor(-100);
  CHECK(time_text() == QStringLiteral("Dec 19, 00:00 CST"));
  CHECK(rig.panel().clearKeyedCursor());
  rig.turn();
  CHECK_FALSE(rig.panel().cursor().shown);
  // Escape is another's now, and so it is over the pointer's crosshair.
  CHECK_FALSE(rig.panel().clearKeyedCursor());
  rig.panel().setHover(0.5);
  CHECK_FALSE(rig.panel().clearKeyedCursor());
  rig.turn();
  CHECK(rig.panel().cursor().shown);
}

TEST_CASE("a keyboard crosshair that the window leaves is gone",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(
      content_from({{.step = 1h, .count = 101}}, range(t0, t0 + 100h + 1ms)));
  rig.chart.zoomAt(0.0, 0.1);
  rig.panel().stepCursor(1);
  rig.turn();
  REQUIRE(rig.panel().cursor().time_text ==
          QStringLiteral("Dec 19, 05:00 CST"));
  // Still in the window: it stays at its time.
  rig.chart.panBy(0.4);
  rig.turn();
  CHECK(rig.panel().cursor().shown);
  CHECK(rig.panel().keyed() == t0 + 5h);

  rig.chart.panBy(2.0);
  rig.turn();
  CHECK_FALSE(rig.panel().cursor().shown);
  CHECK_FALSE(rig.panel().clearKeyedCursor());
  // It does not come back with the window, and a step starts at the middle.
  rig.chart.panToStart();
  rig.turn();
  CHECK_FALSE(rig.panel().cursor().shown);
  rig.chart.panBy(2.0);
  rig.panel().stepCursor(1);
  rig.turn();
  CHECK(rig.panel().cursor().time_text == QStringLiteral("Dec 20, 01:00 CST"));
}

// ---- What the keyboard says ----

namespace {

constexpr auto rest_time = app::ChartSurface::announce_time;

/// What a surface announced.
struct Announced {
  explicit Announced(const app::ChartSurface& surface) {
    QObject::connect(&surface, &app::ChartSurface::announced, &context,
                     [this](const QString& text) { heard << text; });
  }
  QObject context;
  QStringList heard;
};

}  // namespace

TEST_CASE("the keyboard's readout is announced once it rests",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from({{.count = 241}}));
  const Announced announced{rig.panel()};
  // Held: its first step, the wait, then its repeats up to the last.
  rig.panel().stepCursor(1);
  rig.time.advance(rest_time - 1ms);
  CHECK(announced.heard.isEmpty());
  rig.time.advance(1ms);
  CHECK(announced.heard == QStringList{rig.panel().cursor().description});
  for (int i = 0; i < 20; ++i) {
    rig.panel().stepCursor(1);
    rig.time.advance(30ms);
  }
  CHECK(announced.heard.size() == 1);
  rig.time.advance(rest_time);
  REQUIRE(announced.heard.size() == 2);
  CHECK(announced.heard.back() == rig.panel().cursor().description);
  // Nothing follows: not at the hand's zoom, which gives the values another
  // digit, nor where the keyboard finds no more samples.
  const QString digits = rig.panel().cursor().description;
  rig.chart.zoomAt(0.5, 0.2);
  rig.turn();
  REQUIRE(rig.panel().cursor().keyed);
  REQUIRE(rig.panel().cursor().description != digits);
  rig.time.advance(1s);
  CHECK(announced.heard.size() == 2);

  SECTION("the pointer takes it before the rest") {
    rig.panel().stepCursor(1);
    rig.turn();
    rig.panel().setHover(0.3);
    rig.time.advance(1s);
    CHECK(announced.heard.size() == 2);
  }
  SECTION("the pointer's own says nothing") {
    for (int i = 0; i < 5; ++i) {
      rig.panel().setHover(0.1 * i);
      rig.time.advance(1s);
    }
    CHECK(announced.heard.size() == 2);
  }
  SECTION("Escape before the rest") {
    rig.panel().stepCursor(1);
    rig.turn();
    CHECK(rig.panel().clearKeyedCursor());
    rig.time.advance(1s);
    CHECK(announced.heard.size() == 2);
  }
  SECTION("hidden before the rest") {
    rig.panel().stepCursor(1);
    rig.turn();
    rig.panel().setActive(false);
    rig.time.advance(1s);
    CHECK(announced.heard.size() == 2);
  }
  SECTION("at the last sample a held key says no more") {
    rig.chart.resetZoom();
    rig.panel().stepCursor(1000);
    rig.time.advance(rest_time);
    REQUIRE(announced.heard.size() == 3);
    rig.panel().stepCursor(1);
    rig.time.advance(1s);
    CHECK(announced.heard.size() == 3);
  }
}

TEST_CASE("the window that a key moved is announced once the keys rest",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from(gauge_specs()));
  const Announced announced{rig.panel()};
  // With a crosshair, whose digits change with the zoom: one text, the
  // window's.
  rig.panel().stepCursor(1);
  rig.time.advance(1s);
  REQUIRE(announced.heard.size() == 1);
  for (int i = 0; i < 3; ++i) {
    rig.chart.zoomAt(0.5, 0.25);
    rig.panel().announceWindow();
    rig.time.advance(30ms);
  }
  CHECK(announced.heard.size() == 1);
  rig.time.advance(rest_time);
  REQUIRE(announced.heard.size() == 2);
  CHECK(announced.heard.back() == rig.panel().window().full_text);

  // The last key counts: a step after it.
  rig.panel().announceWindow();
  rig.panel().stepCursor(1);
  rig.time.advance(1s);
  REQUIRE(announced.heard.size() == 3);
  CHECK(announced.heard.back() == rig.panel().cursor().description);

  // A drag or a wheel says nothing.
  rig.chart.resetZoom();
  rig.time.advance(1s);
  CHECK(announced.heard.size() == 3);
}

TEST_CASE("the pointer and the keyboard share one crosshair",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from({{.step = 1h, .count = 11}}));
  app::ChartSurface& panel = rig.panel();
  const auto keyed = [&] {
    rig.turn();
    return panel.cursor().keyed;
  };
  panel.setHover(0.75);
  CHECK_FALSE(keyed());
  // The keys go on from where the pointer is.
  panel.stepCursor(1);
  CHECK(keyed());
  CHECK(panel.cursor().time_text == QStringLiteral("Dec 19, 08:00 CST"));
  // A hover without a motion, as when an item moves under the pointer.
  panel.setHover(0.75);
  CHECK(keyed());
  // The pointer moves: it takes the crosshair.
  panel.setHover(0.76);
  CHECK_FALSE(keyed());
  panel.stepCursor(1);
  CHECK(keyed());
  // Leaving the plot does not take it, however QML says so.
  panel.clearHover();
  CHECK(keyed());
  panel.setHover(std::numeric_limits<double>::quiet_NaN());
  CHECK(keyed());
  // Coming back to the same place is a motion.
  panel.setHover(0.76);
  CHECK_FALSE(keyed());
  CHECK(panel.cursor().shown);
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
    rig.show_more(
        content_from({{.step = 1h, .count = 5}}, range(t0, t0 + 24h)));
    CHECK(rig.panel().cursor().shown);
    CHECK(rig.panel().cursor().time_text ==
          QStringLiteral("Dec 19, 04:00 CST"));
    CHECK(rig.row(0, Row::StateRole) == Row::Value);
  }
  SECTION("by another cadence: on a sample again") {
    rig.show_more(content_from({{.step = 25min, .count = 58}}));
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

TEST_CASE("Restore brings the keyboard's crosshair back to a sample",
          "[app][chart][chart_surface]") {
  Rig rig;
  rig.show(content_from({{.count = 241}}));  // a day of 6 minutes
  rig.panel().stepCursor(1);
  rig.panel().stepCursor(100);  // Dec 19, 22:00 CST
  rig.turn();
  const app::ChartState left = mov::test::must(rig.chart.state());
  REQUIRE(left.keyed.has_value());
  rig.show({});
  REQUIRE_FALSE(rig.panel().cursor().shown);

  SECTION("its own content: where it was") {
    rig.show(content_from({{.count = 241}}), app::Restore{left});
    CHECK(rig.panel().cursor().keyed);
    CHECK(rig.panel().cursor().time_text ==
          QStringLiteral("Dec 19, 22:00 CST"));
    CHECK(rig.chart.state() == left);
  }
  SECTION("other samples: at the nearest one") {
    rig.show(content_from({{.step = 1h, .count = 5}}, range(t0, t0 + 24h)),
             app::Restore{left});
    CHECK(rig.panel().cursor().time_text ==
          QStringLiteral("Dec 19, 04:00 CST"));
    CHECK(rig.row(0, Row::StateRole) == Row::Value);
  }
  SECTION("the pointer has come meanwhile: its own") {
    rig.panel().setHover(0.25);
    rig.show(content_from({{.count = 241}}), app::Restore{left});
    CHECK(rig.panel().cursor().shown);
    CHECK_FALSE(rig.panel().cursor().keyed);
  }
}

TEST_CASE("another zone rewrites the crosshair's time, not its instant",
          "[app][chart][chart_surface]") {
  // Chicago sets its clocks back at 2026-11-01 07:00 UTC.
  const core::Time second_half_past_one{
      std::chrono::sys_days{std::chrono::year{2026} / 11 / 1} + 7h + 30min};
  const auto in_zone = [&](const QTimeZone& zone) {
    return content_of(
        {chart_series(
            {.begin = second_half_past_one - 10h, .step = 1h, .count = 21},
            station("8729840"))},
        std::nullopt, zone);
  };
  Rig rig;
  rig.show(in_zone(chicago()));
  rig.panel().stepCursor(1);
  rig.turn();
  const double x = rig.panel().cursor().x;
  CHECK(rig.panel().cursor().time_text == QStringLiteral("Nov 1, 01:30 CST"));
  CHECK(rig.panel().zoneText() == QStringLiteral("CDT/CST"));
  rig.show_more(in_zone(QTimeZone::utc()));
  CHECK(rig.panel().cursor().time_text == QStringLiteral("Nov 1, 07:30 UTC"));
  CHECK(rig.panel().zoneText() == QStringLiteral("UTC"));
  CHECK(rig.panel().cursor().x == x);
  rig.show_more(in_zone(chicago()));
  CHECK(rig.panel().cursor().time_text == QStringLiteral("Nov 1, 01:30 CST"));
}

TEST_CASE("series hidden under a keyboard crosshair",
          "[app][chart][chart_surface]") {
  auto specs = gauge_specs();
  specs[gauge::predicted].step = 1h;
  specs[gauge::predicted].count = 73;
  Rig rig;
  rig.show(content_from(specs));
  rig.panel().stepCursor(1);
  rig.panel().stepCursor(1);
  rig.turn();
  REQUIRE(rig.panel().cursor().time_text ==
          QStringLiteral("Dec 20, 12:06 CST"));
  // The keys now follow the hourly prediction: on one of its samples.
  rig.chart.setVisible(gauge::observed, false);
  rig.turn();
  CHECK(rig.panel().cursor().time_text == QStringLiteral("Dec 20, 12:00 CST"));
  // Nothing shown: no crosshair, no key to move it, and none that comes back.
  rig.chart.setVisible(gauge::predicted, false);
  rig.turn();
  CHECK_FALSE(rig.panel().cursor().shown);
  rig.panel().stepCursor(1);
  rig.chart.setVisible(gauge::observed, true);
  rig.turn();
  CHECK_FALSE(rig.panel().cursor().shown);
}

TEST_CASE("a keyboard crosshair waits while the new content shows no series",
          "[app][chart][chart_surface]") {
  Rig rig;
  app::ChartSurface& panel = rig.panel();
  const auto series =
      content_from({{.step = 1h, .count = 101}}, range(t0, t0 + 100h + 1ms));
  rig.show(series);
  rig.chart.zoomAt(0.0, 0.1);
  panel.stepCursor(1);
  app::ChartState hidden = mov::test::must(rig.chart.state());
  REQUIRE(hidden.keyed == t0 + 5h);
  hidden.visible = {false};
  rig.show({});
  rig.show(series, app::Restore{hidden});
  REQUIRE_FALSE(panel.cursor().shown);
  const auto shown_again = [&] {
    rig.chart.setVisible(0, true);
    rig.turn();
    return panel.cursor().shown;
  };

  SECTION("a series is shown: where it was") {
    CHECK(shown_again());
    CHECK(panel.keyed() == t0 + 5h);
  }
  SECTION("more content without a shown one: it waits on") {
    CHECK(mov::test::must(rig.chart.state()).keyed == t0 + 5h);
    rig.show(series, app::Restore{mov::test::must(rig.chart.state())});
    CHECK(shown_again());
  }
  SECTION("Escape: gone, and the key is another's") {
    CHECK_FALSE(panel.clearKeyedCursor());
    CHECK_FALSE(shown_again());
  }
  SECTION("the pointer has come and gone") {
    panel.setHover(0.2);
    panel.clearHover();
    CHECK_FALSE(shown_again());
  }
  SECTION("the window has left it") {
    rig.chart.panBy(3.0);
    rig.chart.panToStart();
    CHECK_FALSE(shown_again());
  }
  SECTION("the chart was cleared") {
    rig.show({});
    rig.show(series, app::Restore{.state = {.viewport = hidden.viewport,
                                            .visible = {true}}});
    CHECK_FALSE(panel.cursor().shown);
  }
  SECTION("the user hides the last shown series: it does not wait for that") {
    CHECK(shown_again());
    rig.chart.setVisible(0, false);
    CHECK_FALSE(shown_again());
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
  rig.panel().setHover(std::numeric_limits<double>::infinity());
  rig.turn();
  CHECK(rig.panel().cursor().x == 440.0);
  // NaN is a place in a plot without a width.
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
  const app::PaneDrawing pane = rig.drawing().panes.front();
  CHECK(pane.range != pane.fitted);
  rig.time.advance(61min);
  CHECK_FALSE(rig.panel().now().shown);
  CHECK(rig.panel().take_costs().drawings == 1);
  CHECK(rig.drawing().panes.front().range ==
        rig.drawing().panes.front().fitted);
}

TEST_CASE("now entering the window takes its room",
          "[app][chart][chart_surface]") {
  // Asked for from an hour ahead, in a clock that was wrong.
  Rig rig{t0 - 1h};
  rig.show(content_from(gauge_specs(), range(t0, t0 + 72h)));
  CHECK_FALSE(rig.panel().now().shown);
  CHECK(rig.drawing().panes.front().range ==
        rig.drawing().panes.front().fitted);
  rig.time.advance(61min);
  CHECK(rig.panel().now().shown);
  CHECK(rig.panel().take_costs().drawings == 1);
  CHECK(rig.drawing().panes.front().range !=
        rig.drawing().panes.front().fitted);
}

// ---- The overview ----

TEST_CASE("the overview follows content, visibility and width only",
          "[app][chart][chart_surface]") {
  Rig rig;
  app::ChartSurface& expanded = *rig.chart.expanded();
  auto geometry = expanded_geometry();
  expanded.setGeometry(geometry);
  expanded.setActive(true);
  rig.show(content_from(gauge_specs()));
  CHECK(expanded.take_costs().overviews == 1);
  REQUIRE(expanded.overview_lines(gauge::observed).size() == 1);
  CHECK(expanded.overview_lines(gauge::predicted).size() == 1);
  CHECK(expanded.overview_lines(gauge::residual)
            .isEmpty());  // hidden, and another axis
  const double first =
      expanded.overview_lines(gauge::observed).front().front().x();

  const SignalCount changed{expanded, &app::ChartSurface::overviewChanged};
  const app::OverviewAxis axis = expanded.overview();
  rig.chart.zoomAt(0.5, 0.05);
  expanded.setHover(0.5);
  rig.turn();
  CHECK(expanded.take_costs().overviews == 0);
  CHECK(expanded.overview() == axis);  // the span's values, not the window's
  CHECK(changed.count == 0);
  CHECK(expanded.overview_lines(gauge::observed).front().front().x() == first);

  rig.chart.setVisible(gauge::predicted, false);
  rig.turn();
  CHECK(changed.count == 1);
  CHECK(expanded.overview_lines(gauge::predicted).isEmpty());
  geometry.pane_heights_px = {200.0};
  expanded.setGeometry(geometry);
  rig.turn();
  CHECK(changed.count == 1);
  geometry.overview_width_px = 300.0;
  expanded.setGeometry(geometry);
  rig.turn();
  CHECK(changed.count == 2);
  // Its dates are spaced as wide as they are drawn.
  geometry.time_labels.day_px = 90.0;
  expanded.setGeometry(geometry);
  rig.turn();
  CHECK(changed.count == 3);
  CHECK(expanded.overviewDates().size() == 4);
}

TEST_CASE("the overview's dashes ask its own width, and high contrast's limit",
          "[app][chart][chart_surface]") {
  Rig rig;
  app::ChartSurface& expanded = *rig.chart.expanded();
  auto geometry = expanded_geometry();
  geometry.overview_width_px = 440.0;
  expanded.setGeometry(geometry);
  expanded.setActive(true);
  rig.show(content_from({hourly_tide(14)}));  // 336 of 364 hours
  const auto dashed = [&expanded] {
    return expanded.overview_drawing().series.front().pattern !=
           view::LinePattern::solid;
  };
  CHECK(dashed());
  geometry.min_dashed_swing_px = 12.5;
  expanded.setGeometry(geometry);
  rig.turn();
  CHECK_FALSE(dashed());
  geometry.overview_width_px = 880.0;
  expanded.setGeometry(geometry);
  rig.turn();
  CHECK(dashed());
}

// ---- What stands at the first pane's top ----

TEST_CASE("the first pane keeps Now's room while zoomed if the pill is away",
          "[app][chart][chart_surface]") {
  Rig rig;
  auto geometry = panel_geometry();
  geometry.zoom_pill_px = 0.0;
  // A day more than there are data, and now inside it.
  rig.show(content_from(gauge_specs(), range(t0, after_the_data + 24h)));
  const auto top = [&rig] {
    const app::PaneDrawing pane = rig.drawing().panes.front();
    const double highest = 0.546;  // of the gauge
    return pane.y_of(highest);
  };
  rig.chart.zoomAt(1.0, 0.9);
  rig.panel().setGeometry(geometry);
  rig.turn();
  REQUIRE(rig.panel().now().shown);
  CHECK(top() >= 16.0);
  // Out of the window it needs none.
  rig.chart.panToStart();
  rig.chart.zoomAt(0.0, 0.5);
  rig.turn();
  REQUIRE_FALSE(rig.panel().now().shown);
  CHECK(top() < 16.0);
}
