// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The chart's line layer (LineLayer.qml, GraphsLineFeeder) on Qt Quick's
// software renderer: what it draws of a surface's frames, when it calls Qt
// Graphs, and that its lines last. Where exactly the pixels are:
// test_line_layer_pixels.cpp (label gui).

#include <QAbstractItemModel>
#include <QColor>
#include <QImage>
#include <QList>
#include <QObject>
#include <QPointF>
#include <QQmlEngine>
#include <QQmlListReference>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QVariant>
#include <QtGraphs/QAbstractSeries>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "line_layer_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/ui/chart/graphs_line_feeder.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/series_display.hpp"

namespace app = mov::app;
namespace chart = mov::test::chart;
namespace core = mov::core;
namespace lines = mov::test::lines;
namespace ui = mov::ui;
namespace view = mov::view;
using lines::LineRig;
using lines::LineView;
using namespace std::chrono_literals;

namespace {

/// The gauge's three series, all shown: observed and predicted in a pane, the
/// residual in the next.
[[nodiscard]] app::ChartContent gauge() {
  std::vector<app::ChartSeries> series;
  for (const chart::SeriesSpec& spec : chart::gauge_specs()) {
    series.push_back(chart::chart_series(spec, chart::station("8729840")));
    series.back().starts_visible = true;
  }
  return chart::content_of(std::move(series));
}

/// The gauge, its observed series with an outage every two hours and its
/// predicted one every five: dozens of lines, more than the 16 std::sort keeps
/// in their order by chance.
[[nodiscard]] app::ChartContent gappy_gauge() {
  std::vector<chart::SeriesSpec> specs = chart::gauge_specs();
  specs[0] =
      lines::with_outages(specs[0], [](std::size_t i) { return i % 20 >= 10; });
  specs[1] =
      lines::with_outages(specs[1], [](std::size_t i) { return i % 50 >= 30; });
  return chart::content_from(specs);
}

/// Counts what the lines of `layer` tell their view: that they changed, which
/// makes it draw again.
class LineUpdates {
 public:
  explicit LineUpdates(const QQuickItem& layer) {
    const auto* const graphs =
        layer.findChild<QQuickItem*>(QStringLiteral("graphs"));
    REQUIRE(graphs != nullptr);
    const auto lines = graphs->findChildren<QAbstractSeries*>();
    REQUIRE_FALSE(lines.isEmpty());
    for (QAbstractSeries* const line : lines) {
      QObject::connect(line, &QAbstractSeries::update, &context_,
                       [this] { ++count_; });
    }
  }
  [[nodiscard]] int count() const noexcept { return count_; }

 private:
  int count_ = 0;
  QObject context_;
};

}  // namespace

TEST_CASE("A layer draws the lines of its pane", "[ui][lines]") {
  LineRig rig{gauge()};
  LineView& view = rig.view();
  CHECK(view.pane(0).property("drawnLines").toInt() == 2);
  CHECK(view.pane(1).property("drawnLines").toInt() == 1);
  CHECK(view.layer(QStringLiteral("overview")).property("drawnLines").toInt() ==
        2);
  const auto upper = lines::shoot(view, view.pane(0));
  const auto lower = lines::shoot(view, view.pane(1));
  const auto any_of = [](const lines::PlotShot& shot, QColor ink) {
    return shot.down(100.0, ink).width > 0.5;
  };
  CHECK(any_of(upper, view.token("observed")));
  CHECK(any_of(lower, view.token("residual")));

  SECTION("a hidden series leaves") {
    rig.chart().setVisible(0, false);
    rig.turn();
    CHECK(view.pane(0).property("drawnLines").toInt() == 1);
    CHECK(rig.chart().visibility()[1]);
  }
  SECTION(
      "an empty chart has no layer, and one drawing the overview has none "
      "of its lines") {
    rig.chart().set_content({}, app::Reset{});
    rig.turn();
    CHECK(view.harness().find(QStringLiteral("pane0")) == nullptr);
    CHECK(
        view.layer(QStringLiteral("overview")).property("drawnLines").toInt() ==
        0);
  }
}

TEST_CASE("The plot area is the layer without its margins", "[ui][lines]") {
  LineRig rig{gauge()};
  const QQuickItem& layer = rig.view().pane(0);
  CHECK(layer.property("plotArea").toRectF() ==
        QRectF{40.0, 0.0, 440.0, 140.0});
  const auto* const graphs =
      layer.findChild<QQuickItem*>(QStringLiteral("graphs"));
  REQUIRE(graphs != nullptr);
  CHECK(graphs->property("plotArea").toRectF() ==
        layer.property("plotArea").toRectF());
}

TEST_CASE("A frame with the same lines makes no Qt Graphs call",
          "[ui][lines]") {
  LineRig rig{gappy_gauge()};
  const QQuickItem& layer = rig.view().pane(0);
  ui::GraphsLineFeeder& feeder = LineView::feeder(layer);
  const ui::FeedCosts first = feeder.take_costs();
  const auto drawn = static_cast<std::uint32_t>(feeder.drawnLines());
  REQUIRE(drawn > 40);
  CHECK(first.made == drawn);
  CHECK(first.filled == drawn);
  const LineUpdates updates{layer};

  SECTION("a new drawing of the same lines") {
    // Fewer value ticks: level 1 runs again.
    app::SurfaceGeometry geometry = chart::panel_geometry();
    geometry.min_value_spacing_px = 60.0;
    geometry.zoom_pill_px = 0.0;
    geometry.now_label_px = 0.0;
    geometry.device_pixel_ratio = rig.view().grab().devicePixelRatio();
    static_cast<void>(rig.surface().take_costs());
    rig.surface().setGeometry(geometry);
    rig.turn();
    CHECK(rig.surface().take_costs().drawings == 1);
    const ui::FeedCosts again = feeder.take_costs();
    CHECK(again.frames >= 1);
    CHECK(again.graphs_calls() == 0);
    CHECK(updates.count() == 0);
  }
  SECTION("a hover: not even a frame") {
    rig.surface().setHover(0.4);
    rig.turn();
    CHECK(feeder.take_costs().frames == 0);
    CHECK(updates.count() == 0);
  }
  SECTION("a pan: the overview keeps its lines") {
    rig.chart().zoomAt(0.5, 0.5);
    rig.turn();
    CHECK(feeder.take_costs().filled > 0);
    CHECK(updates.count() > 0);
    ui::GraphsLineFeeder& overview =
        LineView::feeder(rig.view().layer(QStringLiteral("overview")));
    static_cast<void>(overview.take_costs());
    rig.chart().panBy(0.1);
    rig.turn();
    CHECK(overview.take_costs().frames == 0);
    CHECK(feeder.take_costs().filled > 0);
  }
}

TEST_CASE("A used layer draws what a new one does", "[ui][lines]") {
  // Qt Graphs keeps a shape path per line and hands them out anew on each
  // polish: a path no line gets keeps drawing what it had. So whatever a layer
  // went through, its picture is a new layer's.
  LineRig rig{gappy_gauge()};
  const auto same_as_new = [&rig](const char* after) {
    INFO("after " << after);
    LineView fresh{rig.chart()};
    CHECK(rig.view().grab() == fresh.grab());
  };
  same_as_new("nothing");
  rig.chart().setVisible(0, false);
  rig.turn();
  same_as_new("hiding the observed series");
  rig.chart().zoomAt(0.3, 0.1);
  rig.turn();
  same_as_new("zooming in");
  rig.chart().setVisible(0, true);
  rig.turn();
  same_as_new("showing it again");
  rig.chart().setVisible(1, false);
  rig.turn();
  same_as_new("hiding the predicted series");
  rig.chart().panBy(0.7);
  rig.turn();
  same_as_new("a pan");
  rig.chart().resetZoom();
  rig.turn();
  same_as_new("zooming out");
  rig.chart().set_content(gauge(), app::Reset{});
  rig.turn();
  same_as_new("new content");
}

TEST_CASE("The pool grows to the most lines shown and no further",
          "[ui][lines]") {
  LineRig rig{gappy_gauge()};
  ui::GraphsLineFeeder& feeder = LineView::feeder(rig.view().pane(0));
  static_cast<void>(feeder.take_costs());
  for (int i = 0; i < 3; ++i) {
    rig.chart().zoomAt(0.5, 0.2);
    rig.turn();
    rig.chart().resetZoom();
    rig.turn();
  }
  CHECK(feeder.take_costs().made == 0);
}

TEST_CASE("The lines last when JavaScript's garbage is collected",
          "[ui][lines]") {
  LineRig rig{gappy_gauge()};
  LineView& view = rig.view();
  auto* const graphs =
      view.pane(0).findChild<QQuickItem*>(QStringLiteral("graphs"));
  REQUIRE(graphs != nullptr);
  const QImage before = view.grab();
  const int drawn = view.pane(0).property("drawnLines").toInt();
  for (int i = 0; i < 3; ++i) {
    view.harness().engine().collectGarbage();
    mov::test::flush_deferred_deletes();
  }
  CHECK(QQmlListReference{graphs, "seriesList"}.count() == drawn);
  CHECK(view.grab() == before);
}

TEST_CASE("A theme or contrast change needs no new frame", "[ui][lines]") {
  const auto level = [](std::size_t) { return core::finite_or_missing(1.0); };
  LineRig rig{chart::content_from({{.sample = level}})};
  LineView& view = rig.view();
  ui::GraphsLineFeeder& feeder = LineView::feeder(view.pane(0));
  const QPointF dot = lines::dot_at(rig, 0.5);
  const auto ink = [&] {
    return lines::shoot(view, view.pane(0)).pixel(dot.x(), dot.y());
  };
  static_cast<void>(feeder.take_costs());
  const QColor light = view.token("observed");
  CHECK(ink() == light);
  // The color alone, which Qt Graphs would not redraw for.
  view.set_token("dark", true);
  const QColor dark = view.token("observed");
  REQUIRE(light != dark);
  CHECK(ink() == dark);
  view.set_token("highContrast", true);
  CHECK(ink() == view.token("observed"));
  const ui::FeedCosts costs = feeder.take_costs();
  CHECK(costs.frames == 0);
  CHECK(costs.filled == 0);
  CHECK(costs.restyled > 0);
  LineView fresh{rig.chart()};
  fresh.set_token("dark", true);
  fresh.set_token("highContrast", true);
  CHECK(view.grab() == fresh.grab());
}

TEST_CASE("The observed series is drawn over the others", "[ui][lines]") {
  // Both at one level: the observed line hides the thinner predicted one.
  const auto level = [](std::size_t) { return core::finite_or_missing(1.0); };
  LineRig rig{chart::content_from(
      {{.role = view::SeriesRole::observed, .sample = level},
       {.role = view::SeriesRole::predicted,
        .quantity = core::Quantity::water_level_prediction,
        .sample = level}})};
  LineView& view = rig.view();
  REQUIRE(view.pane(0).property("drawnLines").toInt() == 2);
  const double y = lines::dot_at(rig, 0.5).y();
  const auto shot = lines::shoot(view, view.pane(0));
  for (const double x : {50.0, 53.0, 56.0, 59.0, 62.0}) {
    CHECK(shot.pixel(x, y) == view.token("observed"));
  }
}

TEST_CASE("Compare's series take their slots' colors", "[ui][lines]") {
  std::vector<app::ChartSeries> series;
  for (std::size_t i = 0; i < 2; ++i) {
    chart::SeriesSpec spec;
    spec.datum = core::VerticalDatum::mllw;
    const double level = 1.0 + static_cast<double>(i);
    spec.sample = [level](std::size_t) {
      return core::finite_or_missing(level);
    };
    series.push_back(chart::chart_series(
        spec, chart::station(i == 0 ? "8729840" : "8735180")));
    series.back().color =
        mov::test::must(view::CompareSlot::make(i + 1));  // B, C
  }
  LineRig rig{chart::content_of(std::move(series))};
  LineView& view = rig.view();
  const auto slot_colors =
      mov::test::token(view.harness(), "compareSlots").value<QList<QColor>>();
  REQUIRE(slot_colors.size() == 6);
  for (int i = 0; i < 2; ++i) {
    const double y = lines::dot_at(rig, 0.5, i).y();
    const auto shot = lines::shoot(view, view.pane(0));
    CHECK(shot.pixel(300.0, y) == slot_colors[i + 1]);
  }
}

TEST_CASE("The overview keeps every station's lines when panes are stacked",
          "[ui][lines]") {
  std::vector<app::ChartSeries> series;
  for (const char* const id : {"8729840", "8735180"}) {
    chart::SeriesSpec spec = lines::steps();
    spec.datum = core::VerticalDatum::mllw;
    series.push_back(chart::chart_series(spec, chart::station(id)));
  }
  LineRig rig{chart::content_of(std::move(series))};
  const auto drawn = [&rig](const char* layer) {
    return rig.view()
        .layer(QString::fromLatin1(layer))
        .property("drawnLines")
        .toInt();
  };
  REQUIRE(drawn("overview") == 2);
  REQUIRE(drawn("pane0") == 2);
  rig.surface().setStacked(true);
  rig.turn();
  CHECK(drawn("pane0") == 1);
  CHECK(drawn("pane1") == 1);
  CHECK(drawn("overview") == 2);
  // Read anew with the panes stacked.
  LineView fresh{rig.chart()};
  CHECK(
      fresh.layer(QStringLiteral("overview")).property("drawnLines").toInt() ==
      2);
}

TEST_CASE("Lone samples are markers, which stay as they move", "[ui][lines]") {
  // Every ten hours an outage of four, with one sample in its middle.
  LineRig rig{chart::content_from(
      {lines::with_outages(lines::steps(), [](std::size_t i) {
        return i % 100 >= 40 and i % 100 < 80 and i % 100 != 60;
      })})};
  LineView& view = rig.view();
  const QQuickItem& layer = view.pane(0);
  ui::GraphsLineFeeder& feeder = LineView::feeder(layer);
  CHECK(layer.property("drawnLines").toInt() == 8);
  REQUIRE(feeder.markers()->rowCount({}) == 7);
  const QPointF dot = lines::dot_of_sample(rig, 360);
  const auto shot = lines::shoot(view, layer);
  CHECK(shot.pixel(dot.x(), dot.y()) == view.token("observed"));

  // A pan that brings in no other sample keeps their items.
  rig.chart().zoomAt(0.5, 0.5);
  rig.turn();
  int made_or_gone = 0;
  const auto count = [&made_or_gone] { ++made_or_gone; };
  const auto* const model = feeder.markers();
  QObject::connect(model, &QAbstractItemModel::modelReset, model, count);
  QObject::connect(model, &QAbstractItemModel::rowsInserted, model, count);
  QObject::connect(model, &QAbstractItemModel::rowsRemoved, model, count);
  rig.chart().panBy(0.01);
  rig.turn();
  CHECK(made_or_gone == 0);
  // None is drawn outside the window.
  rig.chart().zoomAt(0.0, 0.001);
  rig.chart().panToStart();
  rig.turn();
  CHECK(feeder.markers()->rowCount({}) == 0);
}

TEST_CASE("The layer takes no input and shows no text", "[ui][lines]") {
  LineRig rig{gauge()};
  LineView& view = rig.view();
  view.harness().click(view.pane(0));
  CHECK(view.harness().root().property("clicks").toInt() == 1);
  // Qt Graphs' axis renderer makes empty text items even for hidden axes: a
  // screen reader must not meet them.
  CHECK_FALSE(view.harness().accessibility_tree().contains(u"StaticText"));
}

TEST_CASE("A feeder outlives its view and its surface", "[ui][lines]") {
  mov::test::ManualTime time{chart::t0};
  std::optional<app::Chart> chart;
  chart.emplace(time, time);
  chart->set_content(gauge(), app::Reset{});
  ui::GraphsLineFeeder feeder;
  feeder.setSurface(chart->panel());
  feeder.componentComplete();  // without a view it only waits
  CHECK(feeder.drawnLines() == 0);
  {
    LineView view{*chart};
    time.advance(0ms);
    auto* const graphs =
        view.pane(0).findChild<QQuickItem*>(QStringLiteral("graphs"));
    REQUIRE(graphs != nullptr);
    feeder.setView(graphs);
    CHECK(feeder.drawnLines() == 2);
    feeder.setPane(5);  // no such pane
    CHECK(feeder.drawnLines() == 0);
    feeder.setPane(0);
  }
  CHECK(feeder.view() == nullptr);
  ui::LineStyle wider = feeder.style();
  wider.line_width = 3.0;
  feeder.setStyle(wider);
  chart->setVisible(0, false);
  time.advance(0ms);
  chart.reset();
  CHECK(feeder.surface() == nullptr);
  feeder.setPane(1);
}
