// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The expanded chart (docs/chart-design.md §7.2) as it is drawn: the
// overview's lines and the band over them, and what stands at the first plot's
// top while zoomed.

#include <QColor>
#include <QImage>
#include <QRectF>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <cstddef>
#include <utility>
#include <vector>

#include "expanded_chart_rig.hpp"
#include "line_layer_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/core/sample.hpp"
#include "mov/test/design.hpp"

namespace chart = mov::test::chart;
namespace core = mov::core;
namespace lines = mov::test::lines;
using Catch::Matchers::WithinAbs;
using mov::test::expanded_chart::ExpandedRig;
using namespace std::chrono_literals;

namespace {

/// Three days at `value`.
[[nodiscard]] std::vector<chart::SeriesSpec> level(chart::SampleAt value) {
  chart::SeriesSpec spec = chart::gauge_specs()[0];
  spec.sample = std::move(value);
  return {spec};
}

}  // namespace

TEST_CASE("The band is where the window is, and shades the rest",
          "[ui][expanded_chart][chart_pixels]") {
  // Low in the first half of the range, high in the second.
  ExpandedRig rig{chart::content_from(level([](std::size_t i) {
    return core::finite_or_missing(i < 360 ? 0.0 : 1.0);
  }))};
  rig.open();
  rig.chart().zoomAt(0.5, 0.5);
  rig.settle();

  const auto token = [&rig](const char* name) {
    return mov::test::token_color(rig.harness(), name);
  };
  const QRectF strip = rig.strip();
  const lines::PlotShot shot{rig.grab(), strip, token("surfaceSunken")};
  const double quarter = strip.width() / 4.0;
  // The handles are at the window's ends, 8 wide.
  for (const double end : {quarter, 3.0 * quarter}) {
    const lines::Stroke handle =
        shot.along(32.0, end - 8.0, end + 8.0, token("textAccent"));
    CHECK_THAT(handle.centre, WithinAbs(end, 0.8));
    CHECK_THAT(handle.width, WithinAbs(8.0, 1.5));
  }
  // The line, in full inside the band and faded beside it.
  const QColor ink = token("observed");
  const lines::Stroke inside = shot.down(1.5 * quarter, ink);
  const lines::Stroke outside = shot.down(0.5 * quarter, ink);
  const lines::Stroke right = shot.down(3.5 * quarter, ink);
  CHECK(inside.width > 1.5);
  for (const lines::Stroke& shaded : {outside, right}) {
    CHECK(shaded.width > 0.3);
    CHECK(shaded.width < 0.6 * inside.width);
  }
}

TEST_CASE("Zoomed, no line of the expanded chart runs under Now",
          "[ui][expanded_chart][chart_pixels]") {
  ExpandedRig rig{chart::content_from(level([](std::size_t i) {
                                        return core::finite_or_missing(
                                            i / 20 % 2 == 0 ? 0.0 : 1.0);
                                      }),
                                      chart::range(chart::t0, chart::t0 + 96h)),
                  chart::t0 + 72h};
  rig.open();
  rig.chart().zoomAt(1.0, 0.5);
  rig.settle();
  REQUIRE(rig.all("nowLabel").size() == 1);
  const lines::PlotShot shot{
      rig.grab(), rig.view().mapRectToScene(rig.plot(0)),
      mov::test::token_color(rig.harness(), "surfaceSolid")};
  const QColor ink = mov::test::token_color(rig.harness(), "observed");
  // Left of the line at now, across a rise or a fall every 2 hours. A gridline
  // is a small part of the ink.
  double under = 0.0;
  double below = 0.0;
  const int columns = static_cast<int>(rig.surface().now().x - 5.5);
  for (int column = 0; column < columns; ++column) {
    const double x = column + 0.5;
    under = std::max(under, shot.near({x, 7.5}, ink, 7.0).width);
    below = std::max(below, shot.near({x, 27.0}, ink, 12.0).width);
  }
  CHECK(under < 0.4);
  CHECK(below > 1.5);
}
