// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Where the chart's lines are on the screen, on the GPU renderer that the
// application uses: a sample is at the pixel the view-model has for it, a gap
// shows, a far neighbour does not bend the line, and the widths are the
// tokens'. Label gui; tagged [chart_pixels], so mov_ui_tests_chart_dpr1_25,
// _dpr1_5 and _dpr2 run them again at those device pixel ratios. All lengths
// are logical px. Also the pictures for review, in
// build/<preset>/tests/ui/screenshots/ line-layer-<theme>[@<ratio>x].png.

#include <QColor>
#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QList>
#include <QPointF>
#include <QQuickItem>
#include <QScreen>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "line_layer_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/gzip.hpp"
#include "mov/io/part.hpp"
#include "mov/io/read.hpp"
#include "mov/io/wire/coops.hpp"
#include "mov/test/file_text.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "mov/view/series_display.hpp"

namespace app = mov::app;
namespace chart = mov::test::chart;
namespace core = mov::core;
namespace io = mov::io;
namespace lines = mov::test::lines;
namespace view = mov::view;
using lines::LineRig;
using lines::LineView;
using lines::PlotShot;
using lines::Stroke;
using namespace std::chrono_literals;

namespace {

/// `sample` for a series of `role`, in a pane with others of its quantity.
[[nodiscard]] chart::SeriesSpec level(view::SeriesRole role, double value) {
  return {.role = role,
          .quantity = role == view::SeriesRole::predicted
                          ? core::Quantity::water_level_prediction
                          : core::Quantity::water_level,
          .sample = [value](std::size_t) {
            return core::finite_or_missing(value);
          }};
}

/// Checks every level and riser of lines::steps() over the whole span against
/// the view-model's places.
void check_steps(LineRig& rig) {
  LineView& view = rig.view();
  const QColor ink = view.token("observed");
  const PlotShot shot = lines::shoot(view, view.pane(0));
  double risers_off = 0.0;
  for (std::size_t step = 1; step < 14; ++step) {
    const auto at = [&](std::size_t sample) {
      return lines::dot_of_sample(rig, sample);
    };
    const QPointF middle = at((step * 50) + 25);
    const Stroke level = shot.down(middle.x(), ink);
    CAPTURE(step, middle.x(), middle.y(), level.centre, level.width);
    CHECK(std::abs(level.centre - middle.y()) <= shot.off_y());
    CHECK(std::abs(level.width - 2.0) <= 0.25);

    // The riser between two steps, halfway up.
    const QPointF before = at((step * 50) - 1);
    const QPointF after = at(step * 50);
    const double x = (before.x() + after.x()) / 2.0;
    const Stroke riser =
        shot.along((before.y() + after.y()) / 2.0, x - 8.0, x + 8.0, ink);
    CAPTURE(x, riser.centre, riser.width);
    CHECK(std::abs(riser.centre - x) <= shot.off_x());
    risers_off += riser.centre - x;
  }
  CHECK(std::abs(risers_off / 13.0) <= 0.15);
}

}  // namespace

TEST_CASE("A line is where the view-model has its samples",
          "[ui][lines][chart_pixels]") {
  // The crosshair, its dots, the gridlines and the ticks come from the
  // view-model's mapping; the lines from the feeder's and LineLayer's.
  LineRig rig{chart::content_from({lines::steps()})};
  check_steps(rig);
}

TEST_CASE("A plot of any size shows its lines unstretched",
          "[ui][lines][chart_pixels]") {
  // The lines are drawn into a texture. Were its size not whole device pixels
  // and whole logical ones, it would be stretched over its place, by up to 1.3
  // px at the right edge of the second.
  const double width = GENERATE(437.0, 1310.0 / 3.0, 401.5);
  CAPTURE(width);
  LineRig rig{chart::content_from({lines::steps()}),
              {{QStringLiteral("plotWidth"), width}}};
  check_steps(rig);
}

TEST_CASE("A plot on a device pixel has its lines in place to a quarter pixel",
          "[ui][lines][chart_pixels]") {
  // 8 px are 10 and 12 device pixels at 1.25 and 1.5, where the probe's own 11
  // are not whole.
  LineRig rig{chart::content_from({lines::steps()}),
              {{QStringLiteral("plotTop"), 8.0}}};
  REQUIRE(lines::shoot(rig.view(), rig.view().pane(0)).off_y() == 0.25);
  check_steps(rig);
}

TEST_CASE("The lines follow the plot's height without a new frame",
          "[ui][lines][chart_pixels]") {
  LineRig rig{chart::content_from({lines::steps()})};
  LineView& view = rig.view();
  const QPointF dot = lines::dot_of_sample(rig, 325);
  static_cast<void>(rig.surface().take_costs());
  for (const double height : {180.0, 97.0}) {
    CAPTURE(height);
    REQUIRE(view.harness().root().setProperty(
        "paneHeights", QVariant::fromValue(QList<double>{height, 96.0, 96.0})));
    const PlotShot shot = lines::shoot(view, view.pane(0));
    const Stroke level = shot.down(dot.x(), view.token("observed"));
    CAPTURE(dot.y(), level.centre, level.width);
    CHECK(std::abs(level.centre - (dot.y() * height / 140.0)) <= shot.off_y());
    CHECK(std::abs(level.width - 2.0) <= 0.25);
  }
  CHECK(rig.surface().take_costs().drawings == 0);
}

TEST_CASE("A dense line is as thick as its samples spread",
          "[ui][lines][chart_pixels]") {
  // Qt's geometry renderer draws a line of steps shorter than its width up to
  // three times too thick with round joins.
  auto noisy = level(view::SeriesRole::observed, 1.0);
  noisy.sample = [](std::size_t i) {
    return core::finite_or_missing(
        1.0 + (0.02 * static_cast<double>((i * 7919) % 101) / 101.0));
  };
  noisy.step = 1min;
  noisy.count = 1'320;
  // It gives the scale: 0 to 2.
  auto scale = level(view::SeriesRole::predicted, 0.0);
  scale.sample = [](std::size_t i) {
    return core::finite_or_missing(i < 110 ? 0.0 : 2.0);
  };
  scale.count = 220;
  LineRig rig{chart::content_from({noisy, scale})};
  LineView& view = rig.view();
  const double spread =
      std::abs(140.0 * 0.02 /
               (mov::test::must(rig.surface().drawing()).panes[0].range.max() -
                mov::test::must(rig.surface().drawing()).panes[0].range.min()));
  const PlotShot shot = lines::shoot(view, view.pane(0));
  double thickness = 0.0;
  constexpr int places = 40;
  for (int i = 0; i < places; ++i) {
    const double x = 20.0 + (4.0 * i);
    thickness += shot.near({x, lines::dot_at(rig, x / 440.0).y()},
                           view.token("observed"))
                     .width /
                 places;
  }
  CAPTURE(spread, thickness);
  CHECK(thickness >= 1.75);
  CHECK(thickness <= 2.0 + spread + 0.5);
}

TEST_CASE("A zoomed line is where the view-model has its samples",
          "[ui][lines][chart_pixels]") {
  LineRig rig{chart::content_from({lines::steps()})};
  LineView& view = rig.view();
  rig.chart().zoomAt(0.37, 0.08);
  rig.turn();
  const QColor ink = view.token("observed");
  const PlotShot shot = lines::shoot(view, view.pane(0));
  int looked_at = 0;
  for (int i = 0; i < 11; ++i) {
    const double fraction = 0.05 + (0.09 * i);
    const QPointF dot = lines::dot_at(rig, fraction);
    // Not at a riser.
    if (lines::dot_at(rig, fraction - 0.04).y() != dot.y() or
        lines::dot_at(rig, fraction + 0.04).y() != dot.y()) {
      continue;
    }
    ++looked_at;
    CAPTURE(fraction, dot.x(), dot.y());
    CHECK(std::abs(shot.down(dot.x(), ink).centre - dot.y()) <= shot.off_y());
  }
  CHECK(looked_at >= 5);
}

namespace {

/// The probe's plot, 440 px wide, over a series with a fixed number of samples
/// in each device pixel.
class DensePlot {
 public:
  explicit DensePlot(std::size_t samples_per_pixel)
      : per_px_{static_cast<double>(samples_per_pixel) *
                QGuiApplication::primaryScreen()->devicePixelRatio()} {}

  /// The first sample of the device pixel at `x`.
  [[nodiscard]] std::size_t sample_at(double x) const {
    return static_cast<std::size_t>(std::lround(x * per_px_));
  }

  /// `spec`'s samples, a logical pixel's in six minutes.
  [[nodiscard]] app::ChartContent content(chart::SeriesSpec spec) const {
    spec.step = std::chrono::milliseconds{std::llround(360'000.0 / per_px_)};
    spec.count = sample_at(440.0);
    return chart::content_from(
        {std::move(spec)}, chart::range(chart::t0, chart::t0 + (440 * 6min)));
  }

 private:
  double per_px_;
};

}  // namespace

TEST_CASE("A gap of one column shows, a narrower one is joined",
          "[ui][lines][chart_pixels]") {
  // Six samples a device pixel, which are the columns: a gap as long as a
  // column that begins with one is one device pixel wide. Caps would cover it.
  constexpr std::size_t column = 6;
  const DensePlot plot{column};
  const std::size_t wide = plot.sample_at(100.0);
  const std::size_t narrow = plot.sample_at(200.0);
  LineRig rig{plot.content(lines::with_outages(
      level(view::SeriesRole::observed, 1.0), [=](std::size_t i) {
        return (i > wide and i < wide + column) or
               (i > narrow and i < narrow + column - 1);
      }))};
  LineView& view = rig.view();
  REQUIRE(view.pane(0).property("drawnLines").toInt() == 2);
  const QColor ink = view.token("observed");
  const PlotShot shot = lines::shoot(view, view.pane(0));
  const double y = lines::dot_at(rig, 0.5).y();
  // The ink of the pixel `columns_on` after x, on the line.
  const auto inked = [&](double x, int columns_on) {
    return shot.share({x + ((columns_on + 0.5) * shot.step()), y}, ink);
  };
  CAPTURE(y, inked(100.0, -2), inked(100.0, -1), inked(100.0, 0),
          inked(100.0, 1), inked(100.0, 2), inked(200.0, 0));
  CHECK(inked(100.0, -1) > 0.8);
  CHECK(inked(100.0, 0) < 0.2);
  CHECK(inked(100.0, 1) > 0.8);
  CHECK(inked(200.0, 0) > 0.8);
}

TEST_CASE("A gap of three pixels shows in dense data",
          "[ui][lines][chart_pixels]") {
  // The strokes at the gap's ends are nearly upright, and half their width of 2
  // px lies in the gap: one of a single column has ink all over
  // (docs/chart-design.md section 5.2).
  const DensePlot plot{100};
  const std::size_t from = plot.sample_at(200.0);
  const std::size_t to = plot.sample_at(203.0);
  chart::SeriesSpec noisy = level(view::SeriesRole::observed, 0.0);
  noisy.sample = [](std::size_t i) {
    return core::finite_or_missing(static_cast<double>((i * 7919) % 101));
  };
  LineRig rig{plot.content(lines::with_outages(
      noisy, [=](std::size_t i) { return i >= from and i < to; }))};
  LineView& view = rig.view();
  REQUIRE(view.pane(0).property("drawnLines").toInt() == 2);
  const PlotShot shot = lines::shoot(view, view.pane(0));
  const QColor ink = view.token("observed");
  const double beside = shot.down(195.0, ink).width;
  const double inside = shot.down(201.5, ink).width;
  CAPTURE(beside, inside);
  CHECK(beside > 100.0);
  CHECK(inside < 0.15 * beside);
}

TEST_CASE("A stretch too short for a line is seen",
          "[ui][lines][chart_pixels]") {
  // 30 days with two samples of one value every 18 hours: 0.06 px each.
  chart::SeriesSpec spec =
      lines::with_outages(level(view::SeriesRole::observed, 1.0),
                          [](std::size_t i) { return i % 180 >= 2; });
  spec.count = 7'200;
  LineRig rig{chart::content_from({spec})};
  LineView& view = rig.view();
  REQUIRE(view.pane(0).property("drawnLines").toInt() == 40);
  const PlotShot shot = lines::shoot(view, view.pane(0));
  const QColor ink = view.token("observed");
  const app::Drawing& drawing = mov::test::must(rig.surface().drawing());
  for (const QList<QPointF>& line : drawing.series[0].lines) {
    const QPointF at = drawing.place(drawing.panes[0], line.front());
    double most = 0.0;
    for (int i = -2; i <= 2; ++i) {
      most =
          std::max(most, shot.share({at.x() + (i * shot.step()), at.y()}, ink));
    }
    CAPTURE(at.x(), at.y(), most);
    CHECK(most > 0.7);
  }
}

TEST_CASE("A dashed line keeps its dashes wherever a zoomed tide is panned",
          "[ui][lines][chart_pixels]") {
  // Six hours of a tide of hourly predictions. At many of these places the
  // line leaves the plot downwards at one edge.
  LineRig rig{chart::content_from({chart::hourly_tide(10)})};
  LineView& view = rig.view();
  rig.chart().zoomAt(0.5, 6.0 / 239.0);
  rig.turn();
  const QColor ink = view.token("predicted");
  int below = 0;
  for (int pan = 0; pan < 60; ++pan) {
    rig.chart().panBy(0.13);
    rig.turn();
    const app::Drawing& drawing = mov::test::must(rig.surface().drawing());
    const QList<QPointF>& line = drawing.series[0].lines.front();
    below += static_cast<int>(
        drawing.place(drawing.panes[0], line.front()).y() > 140.0 or
        drawing.place(drawing.panes[0], line.back()).y() > 140.0);
    const PlotShot shot = lines::shoot(view, view.pane(0));
    int inked = 0;
    for (int x = 0; x < 440; ++x) {
      inked += static_cast<int>(shot.down(x + 0.5, ink).width > 0.5);
    }
    CAPTURE(pan, inked);
    // Dashes of 4 and gaps of 3: over half of the columns.
    CHECK(inked > 440 * 2 / 5);
  }
  CHECK(below >= 5);
}

TEST_CASE("A tide too dense for its dashes is a solid line",
          "[ui][lines][chart_pixels]") {
  // Either side of the rule's 364 hours in 440 px (view::dashes_show), and at
  // each a few pans.
  struct Row {
    double hours;
    bool dashed;
  };
  const auto row = GENERATE(Row{.hours = 354.0, .dashed = true},
                            Row{.hours = 374.0, .dashed = false});
  constexpr std::size_t samples = 40 * 24;
  LineRig rig{chart::content_from({chart::hourly_tide(samples / 24)})};
  LineView& view = rig.view();
  rig.chart().zoomAt(0.5, row.hours / static_cast<double>(samples - 1));
  const QColor ink = view.token("predicted");
  for (int pan = 0; pan < 6; ++pan) {
    rig.chart().panBy(0.037);
    rig.turn();
    const PlotShot shot = lines::shoot(view, view.pane(0));
    const app::Drawing& drawing = mov::test::must(rig.surface().drawing());
    int seen = 0;
    int inked = 0;
    const auto& line = drawing.series[0].lines.front();
    for (const auto& [from, to] :
         std::views::zip(line, line | std::views::drop(1))) {
      // Halfway between two samples, clear of the turns.
      const QPointF at = (drawing.place(drawing.panes[0], from) +
                          drawing.place(drawing.panes[0], to)) /
                         2.0;
      if (at.x() > 4.0 and at.x() < 436.0) {
        ++seen;
        inked += static_cast<int>(
            shot.along(at.y(), at.x() - 3.0, at.x() + 3.0, ink).width > 0.5);
      }
    }
    CAPTURE(row.hours, pan, seen, inked);
    REQUIRE(seen > 200);
    CHECK((inked == seen) != row.dashed);
    if (row.dashed) {
      // Dashes of 4 and gaps of 3.
      CHECK(inked > seen * 2 / 5);
      CHECK(inked < seen * 4 / 5);
    }
  }
}

TEST_CASE("A far neighbour does not bend the line",
          "[ui][lines][chart_pixels]") {
  // A sample five years before the window and one five years after: 87,600
  // windows of an hour, 2e7 px each way, where a float steps by 2 px.
  const auto far = 5 * 365 * 24h;
  chart::SeriesSpec sparse = level(view::SeriesRole::other, 0.0);
  sparse.begin = chart::t0 + 36h - far;
  sparse.step = 2 * far;
  sparse.count = 2;
  sparse.sample = [](std::size_t i) {
    return core::finite_or_missing(static_cast<double>(i));
  };
  // It gives the scale, and leaves the middle of the plot but for one riser.
  chart::SeriesSpec near = level(view::SeriesRole::observed, 0.0);
  near.sample = [](std::size_t i) {
    return core::finite_or_missing(i < 360 ? 0.2 : 0.8);
  };
  LineRig rig{chart::content_from({near, sparse})};
  LineView& view = rig.view();
  // An hour about the middle of the span, where the far line is at 0.5.
  rig.chart().zoomAt(0.5, 1.0 / (2.0 * 5 * 365 * 24));
  rig.turn();
  const auto& window = rig.surface().window();
  REQUIRE(window.end_ms - window.start_ms < 2.0 * 3'600'000.0);
  REQUIRE(view.pane(0).property("drawnLines").toInt() == 2);
  const view::PlotRange range =
      mov::test::must(rig.surface().drawing()).panes[0].range;
  const double y = (1.0 - range.fraction_of(0.5)) * 140.0;
  const PlotShot shot = lines::shoot(view, view.pane(0));
  const auto colors =
      mov::test::token(view.harness(), "seriesColors").value<QList<QColor>>();
  const QColor ink = colors[3];  // the first other series'
  for (const double x : {1.0, 80.0, 150.0, 330.0, 439.0}) {
    const Stroke stroke = shot.near({x, y}, ink);
    CAPTURE(x, y, stroke.centre, stroke.width);
    CHECK(std::abs(stroke.centre - y) <= shot.off_y());
    CHECK(std::abs(stroke.width - 1.5) <= 0.25);
  }
}

TEST_CASE("Widths and dashes are the tokens'", "[ui][lines][chart_pixels]") {
  LineRig rig{chart::content_from({level(view::SeriesRole::observed, 1.0),
                                   level(view::SeriesRole::predicted, 2.0)})};
  LineView& view = rig.view();
  const double observed_y = lines::dot_at(rig, 0.5, 0).y();
  const double predicted_y = lines::dot_at(rig, 0.5, 1).y();
  REQUIRE(std::abs(observed_y - predicted_y) > 20.0);
  for (const bool high_contrast : {false, true}) {
    for (const bool dark : {false, true}) {
      CAPTURE(high_contrast, dark);
      view.set_token("highContrast", high_contrast);
      view.set_token("dark", dark);
      const PlotShot shot = lines::shoot(view, view.pane(0));
      const double wide = high_contrast ? 3.0 : 2.0;
      const double thin = high_contrast ? 2.5 : 1.5;
      CHECK(std::abs(
                shot.near({220.0, observed_y}, view.token("observed")).width -
                wide) <= 0.25);
      // Dashes of 4 widths and gaps of 3, end to end: 4/7 of the row is ink.
      const QColor ink = view.token("predicted");
      double inked = 0.0;
      double widest = 0.0;
      double thinnest = thin;
      const int pixels =
          static_cast<int>(std::ceil(20.0 * 7.0 * thin / shot.step()));
      for (int i = 0; i < pixels; ++i) {
        const double x = 20.0 + (i * shot.step());
        const double width =
            shot.near({x + (shot.step() / 2.0), predicted_y}, ink).width;
        inked += width * shot.step();
        widest = std::max(widest, width);
        thinnest = std::min(thinnest, width);
      }
      CHECK(std::abs(widest - thin) <= 0.25);
      CHECK(thinnest == 0.0);
      CHECK(std::abs((inked / (20.0 * 7.0 * thin)) - (thin * 4.0 / 7.0)) <=
            0.1);
    }
  }
}

TEST_CASE("A lone sample is a dot where the view-model has it",
          "[ui][lines][chart_pixels]") {
  LineRig rig{chart::content_from(
      {lines::with_outages(lines::steps(), [](std::size_t i) {
        return i > 340 and i < 380 and i != 360;
      })})};
  LineView& view = rig.view();
  const QPointF dot = lines::dot_of_sample(rig, 360);
  const PlotShot shot = lines::shoot(view, view.pane(0));
  const QColor ink = view.token("observed");
  const Stroke across = shot.along(dot.y(), dot.x() - 8.0, dot.x() + 8.0, ink);
  const Stroke down = shot.down(dot.x(), ink);
  CAPTURE(dot.x(), dot.y(), across.centre, across.width, down.centre,
          down.width);
  CHECK(std::abs(across.centre - dot.x()) <= 0.5);
  CHECK(std::abs(down.centre - dot.y()) <= 0.5);
  CHECK(std::abs(across.width - 4.0) <= 0.75);
  CHECK(std::abs(down.width - 4.0) <= 0.75);
}

TEST_CASE("Lines stay on their plot", "[ui][lines][chart_pixels]") {
  // Zoomed in, they go on past both edges; the gutter stays empty.
  LineRig rig{chart::content_from({lines::steps()})};
  LineView& view = rig.view();
  rig.chart().zoomAt(0.5, 0.2);
  rig.turn();
  const PlotShot shot = lines::shoot(view, view.pane(0));
  const QColor ink = view.token("observed");
  for (const double x : {-1.0, -0.25, 440.25, 441.0}) {
    CAPTURE(x);
    CHECK(shot.down(x, ink).width == 0.0);
  }
  CHECK(shot.down(0.25, ink).width > 1.5);
  CHECK(shot.down(439.75, ink).width > 1.5);
}

namespace {

/// A recorded CO-OPS answer (tests/fixtures/ui/chart/provenance.txt).
[[nodiscard]] core::TimeSeries recorded(std::string_view name,
                                        const io::wire::coops::Series& series) {
  const std::string bytes = mov::test::file_text(mov::test::fixture(name));
  const auto body = io::gunzip(std::as_bytes(std::span{bytes}), 1U << 20U);
  REQUIRE(body.has_value());
  auto reply =
      io::wire::coops::read_data(*body, "application/json", series, {});
  REQUIRE(reply.has_value());
  auto* const part = std::get_if<io::Read<io::Part>>(&*reply);
  REQUIRE(part != nullptr);
  REQUIRE(part->value.columns().size() == 1);
  return part->value.columns().begin()->second;
}

/// `series` with an outage of nine hours on 21 December, but for one sample in
/// its middle.
[[nodiscard]] core::TimeSeries with_an_outage(const core::TimeSeries& series) {
  core::TimeAxis times{series.times().begin(), series.times().end()};
  std::vector<core::Sample> samples{series.samples().begin(),
                                    series.samples().end()};
  for (std::size_t i = 640; i < 730; ++i) {
    if (i != 685) {
      samples[i] = core::Missing{};
    }
  }
  auto made = core::TimeSeries::make(std::move(times), std::move(samples),
                                     series.meta());
  REQUIRE(made.has_value());
  return *std::move(made);
}

}  // namespace

TEST_CASE("Pictures of a recorded gauge",
          "[ui][lines][chart_pixels][screenshot]") {
  // Pensacola, 19 to 24 December 2026: observed until the 23rd, predicted to
  // the end, the residual in a pane of its own, the overview.
  namespace coops = io::wire::coops;
  const core::TimeSeries predicted = recorded(
      "ui/chart/coops_8729840_predicted.json.gz",
      coops::Prediction{.interval = core::coops::PredictionInterval::six,
                        .datum = core::coops::Datum::mllw});
  const core::TimeSeries observed = with_an_outage(
      recorded("ui/chart/coops_8729840_observed.json.gz",
               coops::Observation{.series = core::coops::Observed::six_minute,
                                  .datum = core::coops::Datum::mllw}));
  view::DisplayedSeries shown =
      view::display_series({{.series = observed,
                             .role = view::InputRole::observed,
                             .surface = std::nullopt},
                            {.series = predicted,
                             .role = view::InputRole::predicted,
                             .surface = std::nullopt}},
                           core::UnitSystem::metric);
  REQUIRE(shown.series.size() == 3);
  std::vector<app::ChartSeries> series;
  for (view::ShownSeries& s : shown.series) {
    const view::SeriesColor color = s.color();
    series.push_back(
        {.series = std::make_shared<const view::ShownSeries>(std::move(s)),
         .owner = chart::station("8729840"),
         .color = color,
         .label = QStringLiteral("series"),
         .starts_visible = true});
  }
  LineRig rig{chart::content_of(std::move(series))};
  // Five of the ten days of predictions.
  rig.chart().zoomAt(0.0, 0.5);
  rig.turn();
  LineView& view = rig.view();
  CHECK(view.pane(0).property("drawnLines").toInt() == 3);

  const QDir dir(QStringLiteral(MOV_SCREENSHOT_DIR));
  REQUIRE(dir.mkpath(QStringLiteral(".")));
  const auto save = [&](const QString& name) {
    const QImage image = view.grab();
    const QString path = dir.filePath(
        QStringLiteral("line-layer-%1%2.png")
            .arg(name,
                 image.devicePixelRatio() > 1.0
                     ? QStringLiteral("@%1x").arg(image.devicePixelRatio())
                     : QString{}));
    REQUIRE(image.save(path));
    WARN("Screenshot: " << path.toStdString());
  };
  save(QStringLiteral("light"));
  view.set_token("dark", true);
  save(QStringLiteral("dark"));
  view.set_token("highContrast", true);
  save(QStringLiteral("dark-high-contrast"));
  view.set_token("dark", false);
  save(QStringLiteral("light-high-contrast"));
}
