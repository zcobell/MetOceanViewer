// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What a pan of the chart's lines costs the GUI thread, for C15 and GH1, on
// this machine's GL (Mesa's llvmpipe under Xvfb, or the screen's). Hidden; run
// by name in a Release build, at the ratio to be judged:
//   QT_SCALE_FACTOR=2 xvfb-run -a mov_ui_tests "[lines-cost]"
// It only prints. docs/chart-design.md §2.3 has the numbers.

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QVariantMap>
#include <algorithm>
#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "frame_counter.hpp"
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
/// Pans before the first that counts.
constexpr int warm_up = 4;

struct Scenario {
  std::string name;
  /// Of the plot: the expanded chart's, or the Details card's (441).
  double width = 1280.0;
  /// Six stations in one pane, or a gauge's three series in two.
  bool six = true;
  std::chrono::minutes step = 1min;
  std::size_t count = 525'600;
  view::SeriesRole role = view::SeriesRole::observed;
  /// Missing for the last 30 of each `outage_every` samples; 0 for never.
  std::size_t outage_every = 0;
  /// The window's share of the series: panning needs less than all.
  double zoom = 0.98;
};

/// A tide with weather and a little noise, so that a dense column holds a
/// first, a lowest, a highest and a last sample.
[[nodiscard]] chart::SeriesSpec signal(const Scenario& s, std::size_t k,
                                       view::SeriesRole role) {
  const double per_day = 1'440.0 / static_cast<double>(s.step.count());
  const double weather = role == view::SeriesRole::predicted ? 0.0 : 1.0;
  const double tide = role == view::SeriesRole::residual ? 0.0 : 1.0;
  chart::SeriesSpec spec{
      .role = role,
      .quantity = role == view::SeriesRole::predicted
                      ? core::Quantity::water_level_prediction
                  : role == view::SeriesRole::residual
                      ? core::Quantity::difference
                      : core::Quantity::water_level,
      .step = s.step,
      .count = s.count,
      .sample =
          [=](std::size_t i) {
            const double days = static_cast<double>(i) / per_day;
            const double noise = static_cast<double>((i * 7919) % 101) / 101.0;
            return core::finite_or_missing(
                (static_cast<double>(k) * 0.3) +
                (tide * std::sin(days * 12.14)) +
                (weather * ((0.15 * std::sin(days * 0.7)) + (0.03 * noise))));
          },
      .datum = core::VerticalDatum::mllw};
  if (s.outage_every > 0) {
    const std::size_t every = s.outage_every;
    spec = lines::with_outages(std::move(spec), [every](std::size_t i) {
      return i % every >= every - 30;
    });
  }
  return spec;
}

[[nodiscard]] app::ChartContent content_of(const Scenario& s) {
  std::vector<app::ChartSeries> series;
  if (s.six) {
    for (std::size_t k = 0; k < 6; ++k) {
      series.push_back(chart::chart_series(
          signal(s, k, s.role), chart::station("872984" + std::to_string(k))));
      series.back().color = mov::test::must(view::CompareSlot::make(k));
    }
  } else {
    for (const chart::SeriesSpec& gauge : chart::gauge_specs()) {
      chart::SeriesSpec spec = signal(s, 0, gauge.role);
      spec.other_index = gauge.other_index;
      spec.quantity = gauge.quantity;
      spec.label = gauge.label;
      spec.unit = gauge.unit;
      spec.datum = gauge.datum;
      series.push_back(chart::chart_series(spec, chart::station("8729840")));
      series.back().starts_visible = true;
    }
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

/// The longest pass between two signals of a window's render thread since it
/// was last asked: a pan takes a frame more than the one counted, and that one
/// has nothing to do. It may still run when this goes, so the slots own what
/// they write.
class LongestPass {
 public:
  template <class Begin, class End>
  LongestPass(QQuickWindow& window, Begin begin, End end) {
    passes_->clock.start();
    QObject::connect(
        &window, begin, &context_,
        [p = passes_] { p->from = p->clock.nsecsElapsed(); },
        Qt::DirectConnection);
    QObject::connect(
        &window, end, &context_,
        [p = passes_] {
          p->longest = std::max<std::int64_t>(
              p->longest, p->clock.nsecsElapsed() - p->from);
        },
        Qt::DirectConnection);
  }
  [[nodiscard]] double take_ms() {
    return ms(std::chrono::nanoseconds{passes_->longest.exchange(0)});
  }

 private:
  struct Passes {
    QElapsedTimer clock;
    std::atomic<std::int64_t> from = 0;
    std::atomic<std::int64_t> longest = 0;
  };
  std::shared_ptr<Passes> passes_ = std::make_shared<Passes>();
  QObject context_;
};

/// The Shapes under `root`: one per series.
void add_shapes(const QQuickItem& root, std::vector<QQuickItem*>& shapes) {
  const QList<QQuickItem*> children = root.childItems();
  for (QQuickItem* const child : children) {
    if (child->inherits("QQuickShape")) {
      shapes.push_back(child);
    }
    add_shapes(*child, shapes);
  }
}

}  // namespace

TEST_CASE("Cost of a pan of the chart's lines", "[lines-cost][.][benchmark]") {
  const std::vector<Scenario> scenarios{
      {.name = "a year of minutes"},
      {.name = "5 days of it", .zoom = 5.0 / 365.0},
      {.name = "30 days of it, 30 min lost every 6 h",
       .outage_every = 360,
       .zoom = 30.0 / 365.0},
      {.name = "a year of hourly predictions, dashed",
       .step = 60min,
       .count = 8'760,
       .role = view::SeriesRole::predicted},
      {.name = "30 days of 6 min", .step = 6min, .count = 7'200},
      {.name = "the card, 30 days of 6 min",
       .width = 441.0,
       .six = false,
       .step = 6min,
       .count = 7'200},
      {.name = "the card, a year of minutes", .width = 441.0, .six = false}};
  for (const Scenario& scenario : scenarios) {
    lines::LineRig rig{content_of(scenario),
                       {{QStringLiteral("plotWidth"), scenario.width}}};
    rig.chart().zoomAt(0.5, scenario.zoom);
    rig.turn();
    QQuickWindow& window = rig.view().harness().window();
    mov::test::FrameCounter swaps{window};
    LongestPass copy{window, &QQuickWindow::beforeSynchronizing,
                     &QQuickWindow::afterSynchronizing};
    LongestPass recording{window, &QQuickWindow::beforeRendering,
                          &QQuickWindow::afterRendering};
    REQUIRE(swaps.drive(3));

    std::vector<QQuickItem*> shapes;
    int drawn = 0;
    for (int row = 0; row < rig.surface().panes()->rowCount({}); ++row) {
      add_shapes(rig.view().pane(row), shapes);
      drawn += rig.view().pane(row).property("drawnLines").toInt();
    }
    REQUIRE(shapes.size() == (scenario.six ? 6 : 3));
    qsizetype points = 0;
    for (int i = 0; i < std::ssize(shapes); ++i) {
      for (const QList<QPointF>& line : rig.surface().lines(i)) {
        points += line.size();
      }
    }

    // Drawing (make_drawing), feeding (every slot of the frame: the feeders'
    // and the shapes' paths), the shapes' triangles, the copy of them to the
    // scene graph, for which the GUI thread waits, and their sum; then the
    // recording of the frame's commands, the render thread's. Not in here: the
    // GUI thread's wait until that copy begins (the frame before may not be
    // done) and the GPU's time. Qt's log has both (chart-design §2.5).
    constexpr std::array names{"drawing", "feeding", "triangles",
                               "copy",    "GUI",     "recording"};
    std::array<Times, names.size()> times;
    for (int i = 0; i < warm_up + frames; ++i) {
      static_cast<void>(rig.surface().take_costs());
      static_cast<void>(copy.take_ms());
      static_cast<void>(recording.take_ms());
      rig.chart().panBy(i % 2 == 0 ? 0.004 : -0.004);
      rig.turn();
      const app::SurfaceCosts costs = rig.surface().take_costs();
      QElapsedTimer timer;
      timer.start();
      for (QQuickItem* const shape : shapes) {
        shape->ensurePolished();
      }
      const double triangles = static_cast<double>(timer.nsecsElapsed()) / 1e6;
      REQUIRE(swaps.drive(1));
      if (i < warm_up) {
        continue;
      }
      const double copied = copy.take_ms();
      const std::array stages{
          ms(costs.drawing),
          ms(costs.publishing),
          triangles,
          copied,
          ms(costs.drawing) + ms(costs.publishing) + triangles + copied,
          recording.take_ms()};
      for (std::size_t k = 0; k < stages.size(); ++k) {
        times[k].add(stages[k]);
      }
    }
    std::cout << scenario.name << " | " << drawn << " lines, " << points
              << " points";
    for (std::size_t k = 0; k < names.size(); ++k) {
      std::cout << " | " << names[k] << ' ' << times[k];
    }
    std::cout << '\n' << std::flush;
  }
}
