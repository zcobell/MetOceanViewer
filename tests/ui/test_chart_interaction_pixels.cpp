// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What the hand and the clock add to the chart, on the screen
// (docs/chart-design.md §7.1): the crosshair with its dots, the line at now
// with no observation after it, and the room at the top of the first plot in
// which no line runs. Label gui; mov_ui_tests_chart_view_dpr1_5 runs it again
// at a device pixel ratio of 1.5. All lengths are logical px.

#include <QColor>
#include <QImage>
#include <QRectF>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <vector>

#include "chart_view_rig.hpp"
#include "line_layer_rig.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/core/sample.hpp"
#include "mov/test/design.hpp"

namespace chart = mov::test::chart;
namespace core = mov::core;
namespace lines = mov::test::lines;
using Catch::Matchers::WithinAbs;
using mov::test::chart_view::ChartViewRig;
using mov::test::chart_view::whole_gauge;
using namespace std::chrono_literals;

namespace {

/// Three days up and down between 0 and 1 m.
[[nodiscard]] std::vector<chart::SeriesSpec> up_and_down() {
  chart::SeriesSpec spec = chart::gauge_specs()[0];
  spec.sample = [](std::size_t i) {
    return core::finite_or_missing(i / 20 % 2 == 0 ? 0.0 : 1.0);
  };
  return {spec};
}

/// How many of the pixels between two corners of the plot are the observed
/// line's.
[[nodiscard]] int line_pixels(ChartViewRig& rig, double left, double top,
                              double right, double bottom) {
  const lines::PlotShot shot{
      rig.grab(), rig.plot(0),
      mov::test::token_color(rig.harness(), "surfaceSolid")};
  const QColor ink = mov::test::token_color(rig.harness(), "observed");
  int count = 0;
  const auto close = [&ink](QColor c) {
    return std::abs(c.red() - ink.red()) < 24 and
           std::abs(c.green() - ink.green()) < 24 and
           std::abs(c.blue() - ink.blue()) < 24;
  };
  const int columns = static_cast<int>((right - left) / shot.step());
  const int rows = static_cast<int>((bottom - top) / shot.step());
  for (int row = 0; row < rows; ++row) {
    for (int column = 0; column < columns; ++column) {
      count += close(shot.pixel(left + ((column + 0.5) * shot.step()),
                                top + ((row + 0.5) * shot.step())))
                   ? 1
                   : 0;
    }
  }
  return count;
}

}  // namespace

TEST_CASE("The crosshair is where the readout reads",
          "[ui][chart_view][chart_pixels]") {
  ChartViewRig rig{whole_gauge()};
  rig.surface().setHover(0.4);
  rig.settle();
  const double x = rig.surface().cursor().x;
  const QColor paper = mov::test::token_color(rig.harness(), "surfaceSolid");
  const QImage image = rig.grab();
  for (const int row : {0, 1}) {
    INFO("pane " << row);
    const lines::PlotShot shot{image, rig.plot(row), paper};
    // At the foot of the plot, clear of the card and of the lines.
    const lines::Stroke line =
        shot.along(rig.plot(row).height() - 3.0, x - 5.0, x + 5.0,
                   mov::test::token_color(rig.harness(), "textTertiary"));
    CHECK_THAT(line.centre, WithinAbs(x, 0.76));
    CHECK_THAT(line.width, WithinAbs(1.0, 0.51));
  }
  const auto dots = ChartViewRig::all(rig.pane(0), "crosshairDot");
  REQUIRE(dots.size() == 2);
  const QRectF plot = rig.plot(0);
  const QPointF dot = rig.place(*dots[0]).center() - plot.topLeft();
  const lines::PlotShot shot{image, plot, paper};
  CHECK(shot.share({dot.x(), dot.y()},
                   mov::test::token_color(rig.harness(), "observed")) > 0.9);
}

TEST_CASE("No observation is drawn after the line at now",
          "[ui][chart_view][chart_pixels]") {
  ChartViewRig rig{chart::content_from(
                       up_and_down(), chart::range(chart::t0, chart::t0 + 96h)),
                   chart::t0 + 72h};
  const double now = rig.surface().now().x;
  const QRectF plot = rig.plot(0);
  REQUIRE_THAT(now, WithinAbs(0.75 * plot.width(), 0.01));
  const lines::PlotShot shot{
      rig.grab(), plot, mov::test::token_color(rig.harness(), "surfaceSolid")};
  // The line at now, half way up, is under the data's at most.
  const lines::Stroke line =
      shot.along(plot.height() / 3.0, now - 1.0, now + 5.0,
                 mov::test::token_color(rig.harness(), "textSecondary"));
  CHECK(line.width > 0.4);
  CHECK(line_pixels(rig, 0.0, 0.0, now, plot.height()) > 1000);
  CHECK(line_pixels(rig, now + 2.0, 0.0, plot.width(), plot.height()) == 0);
}

TEST_CASE("No line runs under the pill, nor under Now",
          "[ui][chart_view][chart_pixels]") {
  ChartViewRig rig{chart::content_from(
                       up_and_down(), chart::range(chart::t0, chart::t0 + 96h)),
                   chart::t0 + 72h};
  const double width = rig.plot(0).width();
  CHECK(rig.all("nowLabel").size() == 1);
  CHECK(line_pixels(rig, 0.0, 0.0, width, 15.0) == 0);
  CHECK(line_pixels(rig, 0.0, 15.0, width, 34.0) > 100);

  rig.chart().zoomAt(0.4, 0.5);
  rig.settle();
  const auto pill = rig.all("zoomPill");
  REQUIRE(pill.size() == 1);
  // Left of the pill, whose "Reset" is as blue as the line.
  const double free = rig.place(*pill.front()).left() - rig.plot(0).left();
  CHECK(line_pixels(rig, 0.0, 0.0, free, 33.0) == 0);
  CHECK(line_pixels(rig, 0.0, 33.0, rig.plot(0).width(), 50.0) > 100);
}
