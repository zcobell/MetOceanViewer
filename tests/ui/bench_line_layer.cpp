// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What feeding the chart's lines costs the GUI thread, on this machine's GL
// (Mesa's llvmpipe under Xvfb). Hidden; run by name in a Release build:
//   xvfb-run -a mov_ui_tests "[lines-cost]"
// It only prints. docs/chart-design.md §2.3 has the numbers.

#include <QElapsedTimer>
#include <QList>
#include <QPointF>
#include <QQuickItem>
#include <QString>
#include <QVariantMap>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include "graphs_probe.hpp"
#include "line_layer_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/test/must.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/series_display.hpp"

namespace app = mov::app;
namespace chart = mov::test::chart;
namespace core = mov::core;
namespace lines = mov::test::lines;
namespace view = mov::view;
using namespace std::chrono_literals;

namespace {

constexpr int frames = 51;

struct Scenario {
  std::string name;
  /// Every one of a year's series is a tide with noise, so each column holds a
  /// first, a lowest, a highest and a last sample.
  std::chrono::minutes step = 1min;
  std::size_t count = 525'600;
  view::SeriesRole role = view::SeriesRole::observed;
  /// Missing for the last 30 of each `outage_every` samples; 0 for never.
  std::size_t outage_every = 0;
  /// The window's share of the year.
  double zoom = 1.0;
};

/// Six stations' series in one pane.
[[nodiscard]] app::ChartContent six_series(const Scenario& s) {
  std::vector<app::ChartSeries> series;
  for (std::size_t k = 0; k < 6; ++k) {
    const double per_day = 1'440.0 / static_cast<double>(s.step.count());
    chart::SeriesSpec spec{
        .role = s.role,
        .quantity = s.role == view::SeriesRole::predicted
                        ? core::Quantity::water_level_prediction
                        : core::Quantity::water_level,
        .step = s.step,
        .count = s.count,
        .sample =
            [per_day, k](std::size_t i) {
              const double days = static_cast<double>(i) / per_day;
              return core::finite_or_missing(
                  static_cast<double>(k) * 0.3 + std::sin(days * 12.14) +
                  0.05 * static_cast<double>((i * 7919) % 101) / 101.0);
            },
        .datum = core::VerticalDatum::mllw};
    if (s.outage_every > 0) {
      spec = lines::with_outages(std::move(spec), [&s](std::size_t i) {
        return i % s.outage_every >= s.outage_every - 30;
      });
    }
    series.push_back(chart::chart_series(
        spec, chart::station("872984" + std::to_string(k))));
    series.back().color = mov::test::must(view::CompareSlot::make(k));
  }
  return chart::content_of(std::move(series));
}

/// The median and the 95th percentile, in ms.
class Times {
 public:
  void add(double ms) { ms_.push_back(ms); }
  friend std::ostream& operator<<(std::ostream& out, Times t) {
    std::ranges::sort(t.ms_);
    return out << std::fixed << std::setprecision(2) << t.ms_[t.ms_.size() / 2]
               << " / " << t.ms_[t.ms_.size() * 95 / 100];
  }

 private:
  std::vector<double> ms_;
};

[[nodiscard]] double ms(std::chrono::nanoseconds t) {
  return std::chrono::duration<double, std::milli>{t}.count();
}

}  // namespace

TEST_CASE("Cost of six series at 2,560 columns", "[lines-cost][.][benchmark]") {
  const std::vector<Scenario> scenarios{
      {.name = "a year of minutes"},
      {.name = "a year of minutes, 5 days of it", .zoom = 5.0 / 365.0},
      {.name = "a year of minutes, 30 min lost every 6 h, 30 days of it",
       .outage_every = 360,
       .zoom = 30.0 / 365.0},
      {.name = "a year of hourly predictions, dashed",
       .step = 60min,
       .count = 8'760,
       .role = view::SeriesRole::predicted},
      {.name = "the same, 30 days of it",
       .step = 60min,
       .count = 8'760,
       .role = view::SeriesRole::predicted,
       .zoom = 30.0 / 365.0}};
  for (const Scenario& scenario : scenarios) {
    lines::LineRig rig{six_series(scenario),
                       {{QStringLiteral("plotWidth"), 1280.0}}};
    app::SurfaceGeometry geometry = chart::panel_geometry();
    geometry.width_px = 1280.0;
    geometry.device_pixel_ratio = 2.0;
    rig.surface().setGeometry(geometry);
    // Panning needs a window narrower than the span.
    rig.chart().zoomAt(0.5, std::min(scenario.zoom, 0.98));
    rig.turn();
    const QQuickItem& layer = rig.view().pane(0);
    auto& feeder = lines::LineView::feeder(layer);
    auto* const graphs = layer.findChild<QQuickItem*>(QStringLiteral("graphs"));
    REQUIRE(graphs != nullptr);
    const QList<QQuickItem*> shapes = mov::test::graphs::shapes_under(*graphs);
    REQUIRE(shapes.size() == 1);
    mov::test::graphs::FrameCounter swaps{rig.view().harness().window()};
    REQUIRE(swaps.drive(2));
    qsizetype points = 0;
    for (int i = 0; i < 6; ++i) {
      for (const QList<QPointF>& line : rig.surface().lines(i)) {
        points += line.size();
      }
    }
    static_cast<void>(rig.surface().take_costs());

    Times drawing;
    Times feeding;
    Times same;
    Times polishing;
    Times shaping;
    Times to_swap;
    for (int i = 0; i < frames; ++i) {
      rig.chart().panBy(i % 2 == 0 ? 0.004 : -0.004);
      rig.turn();
      const app::SurfaceCosts costs = rig.surface().take_costs();
      drawing.add(ms(costs.drawing));
      // Every slot of the frame: the pane's feeder does nearly all of it.
      feeding.add(ms(costs.publishing));
      const std::int64_t start = swaps.now_ns();
      // What the next frame's polish would do: Qt Graphs' paths, then the
      // shape's geometry.
      QElapsedTimer timer;
      timer.start();
      graphs->ensurePolished();
      polishing.add(static_cast<double>(timer.nsecsElapsed()) / 1e6);
      timer.restart();
      shapes.front()->ensurePolished();
      shaping.add(static_cast<double>(timer.nsecsElapsed()) / 1e6);
      REQUIRE(swaps.drive(1));
      to_swap.add(static_cast<double>(swaps.last_swap_ns() - start) / 1e6);
      // The same frame again.
      timer.restart();
      Q_EMIT rig.surface().drawingChanged();
      same.add(static_cast<double>(timer.nsecsElapsed()) / 1e6);
      REQUIRE(swaps.drive(1));
    }
    std::cout << scenario.name << ": " << feeder.drawnLines() << " lines, "
              << points << " points; median / p95 ms: drawing " << drawing
              << ", feeding " << feeding << ", the same frame again " << same
              << ", Qt Graphs' polish " << polishing << ", its shape "
              << shaping << ", then to the swap " << to_swap << '\n'
              << std::flush;
  }
}
