// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The chart's line layer (LineLayer.qml, LineFeeder) on Qt Quick's software
// renderer: what it draws of a surface's frames, what a frame changes, and that
// its lines last. Where exactly the pixels are:
// test_line_layer_pixels.cpp (label gui).

#include <QAbstractItemModel>
#include <QByteArray>
#include <QColor>
#include <QHash>
#include <QImage>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QQmlEngine>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

#include "line_layer_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_color.hpp"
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
#include "mov/ui/chart/line_feeder.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/series_display.hpp"
#include "window_ratio.hpp"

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

/// Counts the signals of a model: rows made or gone, and cells changed.
class ModelChanges {
 public:
  explicit ModelChanges(const QAbstractItemModel& model) {
    const auto rows = [this] { ++rows_; };
    const auto on = [&](auto signal, auto count) {
      QObject::connect(&model, signal, &context_, count);
    };
    on(&QAbstractItemModel::modelReset, rows);
    on(&QAbstractItemModel::rowsInserted, rows);
    on(&QAbstractItemModel::rowsRemoved, rows);
    on(&QAbstractItemModel::dataChanged, [this] { ++cells_; });
  }
  [[nodiscard]] int rows() const noexcept { return rows_; }
  [[nodiscard]] int cells() const noexcept { return cells_; }

 private:
  int rows_ = 0;
  int cells_ = 0;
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

TEST_CASE("A frame with the same lines changes none", "[ui][lines]") {
  LineRig rig{gappy_gauge()};
  ui::LineFeeder& feeder = LineView::feeder(rig.view().pane(0));
  REQUIRE(feeder.lineCount() > 40);
  REQUIRE(feeder.lines()->rowCount({}) == 2);
  const ModelChanges changes{*feeder.lines()};
  const std::uint32_t frames = feeder.frames_read();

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
    CHECK(feeder.frames_read() > frames);
    CHECK(changes.cells() == 0);
  }
  SECTION("a hover: not even a frame") {
    rig.surface().setHover(0.4);
    rig.turn();
    CHECK(feeder.frames_read() == frames);
  }
  SECTION("a pan: the series keep their items, the overview its lines") {
    rig.chart().zoomAt(0.5, 0.5);
    rig.turn();
    CHECK(changes.cells() > 0);
    const int zoomed = changes.cells();
    const ui::LineFeeder& overview =
        LineView::feeder(rig.view().layer(QStringLiteral("overview")));
    const std::uint32_t overview_frames = overview.frames_read();
    rig.chart().panBy(0.1);
    rig.turn();
    CHECK(changes.cells() > zoomed);
    CHECK(overview.frames_read() == overview_frames);
  }
  CHECK(changes.rows() == 0);
}

TEST_CASE("A used layer draws what a new one does", "[ui][lines]") {
  // Whatever a layer went through, nothing of it is left in the picture.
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

TEST_CASE("The lines last when JavaScript's garbage is collected",
          "[ui][lines]") {
  LineRig rig{gappy_gauge()};
  LineView& view = rig.view();
  const QImage before = view.grab();
  for (int i = 0; i < 3; ++i) {
    view.harness().engine().collectGarbage();
    mov::test::flush_deferred_deletes();
  }
  CHECK(view.grab() == before);
  rig.chart().zoomAt(0.5, 0.5);
  rig.turn();
  CHECK(view.grab() == LineView{rig.chart()}.grab());
}

TEST_CASE("A theme or contrast change needs no new frame", "[ui][lines]") {
  const auto level = [](std::size_t) { return core::finite_or_missing(1.0); };
  LineRig rig{chart::content_from({{.sample = level}})};
  LineView& view = rig.view();
  const ui::LineFeeder& feeder = LineView::feeder(view.pane(0));
  const QPointF dot = lines::dot_at(rig, 0.5);
  const auto ink = [&] {
    return lines::shoot(view, view.pane(0)).pixel(dot.x(), dot.y());
  };
  const std::uint32_t frames = feeder.frames_read();
  const QColor light = view.token("observed");
  CHECK(ink() == light);
  view.set_token("dark", true);
  const QColor dark = view.token("observed");
  REQUIRE(light != dark);
  CHECK(ink() == dark);
  view.set_token("highContrast", true);
  CHECK(ink() == view.token("observed"));
  CHECK(feeder.frames_read() == frames);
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
  ui::LineFeeder& feeder = LineView::feeder(layer);
  CHECK(layer.property("drawnLines").toInt() == 8);
  REQUIRE(feeder.markers()->rowCount({}) == 7);
  const QPointF dot = lines::dot_of_sample(rig, 360);
  const auto shot = lines::shoot(view, layer);
  CHECK(shot.pixel(dot.x(), dot.y()) == view.token("observed"));

  // A pan that brings in no other sample keeps their items.
  rig.chart().zoomAt(0.5, 0.5);
  rig.turn();
  const ModelChanges changes{*feeder.markers()};
  rig.chart().panBy(0.01);
  rig.turn();
  CHECK(changes.cells() > 0);
  CHECK(changes.rows() == 0);
  // None is drawn outside the window.
  rig.chart().zoomAt(0.0, 0.001);
  rig.chart().panToStart();
  rig.turn();
  CHECK(feeder.markers()->rowCount({}) == 0);
}

TEST_CASE("A layer without lines has no texture", "[ui][lines]") {
  // Four samples a pixel: 9 MB for a card's first pane at a ratio of 2.
  LineRig rig{gauge()};
  const auto textured = [&rig](const char* layer) {
    const auto* const canvas =
        rig.view()
            .layer(QString::fromLatin1(layer))
            .findChild<QQuickItem*>(QStringLiteral("canvas"));
    REQUIRE(canvas != nullptr);
    return QQmlProperty::read(canvas, QStringLiteral("layer.enabled")).toBool();
  };
  CHECK(textured("pane0"));
  CHECK(textured("overview"));
  // Hidden, it would be missing from the picture of a closing chart (Leaving).
  QQuickItem& all = *rig.view().layer(QStringLiteral("pane0")).parentItem();
  all.setVisible(false);
  CHECK_FALSE(textured("pane0"));
  all.setVisible(true);
  CHECK(textured("pane0"));
  rig.chart().set_content({}, app::Reset{});
  rig.turn();
  CHECK_FALSE(textured("overview"));
}

TEST_CASE("A texture's size is whole in logical and in device pixels",
          "[ui][lines]") {
  mov::test::QuickHarness harness;
  static_cast<void>(mov::test::require_loaded(harness.load_source(
      "import QtQuick\nimport MetOceanViewer.Design\nItem {}\n")));
  auto* const pixels = harness.engine().singletonInstance<QObject*>(
      QStringLiteral("MetOceanViewer.Design"), QStringLiteral("DevicePixels"));
  REQUIRE(pixels != nullptr);
  struct Row {
    double length;
    double ratio;
    int whole;
  };
  for (const Row& row :
       {Row{.length = 440.0, .ratio = 1.0, .whole = 440},
        Row{.length = 440.2, .ratio = 1.0, .whole = 441},
        Row{.length = 441.0, .ratio = 1.25, .whole = 444},
        Row{.length = 441.0, .ratio = 1.5, .whole = 442},
        Row{.length = 441.0, .ratio = 1.75, .whole = 444},
        Row{.length = 436.7, .ratio = 2.0, .whole = 437},
        // Wayland's: 120 of these are 121 device pixels.
        Row{.length = 1.0, .ratio = 121.0 / 120.0, .whole = 120},
        Row{.length = 121.0, .ratio = 121.0 / 120.0, .whole = 240},
        // No number near it does.
        Row{.length = 10.5, .ratio = std::numbers::sqrt2, .whole = 11},
        Row{.length = 0.0, .ratio = 1.5, .whole = 0}}) {
    CAPTURE(row.length, row.ratio);
    int whole = -1;
    REQUIRE(QMetaObject::invokeMethod(pixels, "whole", Q_RETURN_ARG(int, whole),
                                      Q_ARG(double, row.length),
                                      Q_ARG(double, row.ratio)));
    CHECK(whole == row.whole);
  }
}

TEST_CASE("A texture has the window's pixels, not the screen's",
          "[ui][lines]") {
  LineRig rig{gauge()};
  QQuickWindow& window = rig.view().harness().window();
  REQUIRE(rig.view().harness().root().setProperty("plotWidth", 441.0));
  const auto* const canvas =
      rig.view().pane(0).findChild<QQuickItem*>(QStringLiteral("canvas"));
  REQUIRE(canvas != nullptr);
  mov::test::set_window_ratio(window, 1.5);
  CHECK(canvas->width() == 442.0);
}

TEST_CASE("The line models' cells are what their roles say", "[ui][lines]") {
  using Lines = ui::LineListModel;
  using Markers = ui::LineMarkerListModel;
  using Names = QHash<int, QByteArray>;
  CHECK(Lines{}.roleNames() == Names{{Lines::PolylinesRole, "polylines"},
                                     {Lines::ColorRole, "seriesColor"},
                                     {Lines::ObservedRole, "observed"},
                                     {Lines::PatternRole, "linePattern"},
                                     {Lines::DebutRole, "debut"}});
  CHECK(Markers{}.roleNames() == Names{{Markers::AcrossRole, "across"},
                                       {Markers::UpRole, "up"},
                                       {Markers::ColorRole, "seriesColor"},
                                       {Markers::DebutRole, "debut"}});

  // Station C's three hours, a sample in the middle of an outage.
  const chart::SeriesSpec spec = lines::with_outages(
      {.count = 31},
      [](std::size_t i) { return i > 10 and i < 20 and i != 15; });
  app::ChartSeries series =
      chart::chart_series(spec, chart::station("8729840"));
  const app::ChartColor color = mov::test::must(view::CompareSlot::make(2));
  series.color = color;
  series.debut = app::Debut{.serial = 3};
  series.line = view::LineStyle::dotted;
  std::vector<app::ChartSeries> all;
  all.push_back(std::move(series));
  LineRig rig{chart::content_of(std::move(all))};
  ui::LineFeeder& feeder = LineView::feeder(rig.view().pane(0));
  const auto line = [&](int role) {
    return feeder.lines()->data(feeder.lines()->index(0), role);
  };
  CHECK(line(Lines::PolylinesRole).value<QList<QList<QPointF>>>().size() == 2);
  CHECK(line(Lines::ColorRole).value<app::ChartColor>() == color);
  CHECK(line(Lines::ObservedRole).toBool());
  CHECK(line(Lines::PatternRole).toInt() ==
        static_cast<int>(view::LinePattern::dotted));
  CHECK(line(Lines::DebutRole).toInt() == 3);
  REQUIRE(feeder.markers()->rowCount({}) == 1);
  const auto marker = [&](int role) {
    return feeder.markers()->data(feeder.markers()->index(0), role);
  };
  // The window ends 1 ms after the last sample.
  CHECK(std::abs(marker(Markers::AcrossRole).toDouble() - 0.5) < 1e-6);
  CHECK(marker(Markers::UpRole).toDouble() > 0.0);
  CHECK(marker(Markers::UpRole).toDouble() < 1.0);
  CHECK(marker(Markers::ColorRole).value<app::ChartColor>() == color);
  CHECK(marker(Markers::DebutRole).toInt() == 3);
}

TEST_CASE("The layer takes no input and shows no text", "[ui][lines]") {
  LineRig rig{gauge()};
  LineView& view = rig.view();
  view.harness().click(view.pane(0));
  CHECK(view.harness().root().property("clicks").toInt() == 1);
  CHECK_FALSE(view.harness().accessibility_tree().contains(u"StaticText"));
}

TEST_CASE("A feeder outlives its surface", "[ui][lines]") {
  mov::test::ManualTime time{chart::t0};
  std::optional<app::Chart> chart;
  chart.emplace(time, time);
  chart->set_content(gauge(), app::Reset{});
  ui::LineFeeder feeder;
  feeder.setSurface(chart->panel());
  feeder.setPane(0);
  {
    const LineView view{*chart};  // which makes the surface draw
    time.advance(0ms);
    CHECK(feeder.lineCount() == 0);  // its pane may still come
    feeder.componentComplete();
    CHECK(feeder.lineCount() == 2);
    for (const int none : {5, -1}) {  // -1: a delegate on its way out
      feeder.setPane(none);
      CHECK(feeder.lineCount() == 0);
    }
    feeder.setOverview(true);  // whatever the pane
    CHECK(feeder.lineCount() == 2);
    feeder.setOverview(false);
    CHECK(feeder.lineCount() == 0);
    feeder.setPane(0);
    CHECK(feeder.lineCount() == 2);
  }
  int told = 0;
  QObject::connect(&feeder, &ui::LineFeeder::surfaceChanged, &feeder,
                   [&told] { ++told; });
  chart.reset();
  CHECK(feeder.surface() == nullptr);
  CHECK(told == 1);
  CHECK(feeder.lineCount() == 0);
  CHECK(feeder.lines()->rowCount({}) == 0);
}
