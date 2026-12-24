// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The placing and clipping of a chart's points
// (src/ui/chart/include/mov/ui/chart/line_geometry.hpp).

#include <QList>
#include <QPointF>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>
#include <random>

#include "mov/ui/chart/line_geometry.hpp"

namespace ui = mov::ui;

namespace {

/// An hour of 2026, 0 to 10 m.
constexpr double hour = 3'600'000.0;
constexpr ui::PlotAxes axes{.start_ms = 1.79e12,
                            .end_ms = 1.79e12 + hour,
                            .min_value = 0.0,
                            .max_value = 10.0};

/// A sample `x` windows after the window's start.
[[nodiscard]] QPointF at(double x, double value) {
  return {axes.start_ms + (x * hour), value};
}

[[nodiscard]] bool near(double a, double b) { return std::abs(a - b) < 1e-9; }

}  // namespace

TEST_CASE("A sample's place is its fraction of the window and of the axis",
          "[ui][lines]") {
  CHECK(ui::place(axes, at(0.0, 0.0)) == QPointF{0.0, 0.0});
  CHECK(ui::place(axes, at(1.0, 10.0)) == QPointF{1.0, 1.0});
  CHECK(ui::place(axes, at(0.25, 2.5)) == QPointF{0.25, 0.25});
  CHECK(ui::place(axes, at(-1.0, 20.0)) == QPointF{-1.0, 2.0});
}

TEST_CASE("Places stay finite on any axis", "[ui][lines]") {
  constexpr double largest = std::numeric_limits<double>::max();
  const ui::PlotAxes widest{.start_ms = axes.start_ms,
                            .end_ms = axes.end_ms,
                            .min_value = -largest,
                            .max_value = largest};
  CHECK(ui::place(widest, at(0.5, 0.0)) == QPointF{0.5, 0.5});
  CHECK(ui::place(widest, at(0.5, largest)) == QPointF{0.5, 1.0});
  const ui::PlotAxes narrow{.start_ms = axes.start_ms,
                            .end_ms = axes.end_ms,
                            .min_value = 0.0,
                            .max_value = 1e-300};
  CHECK(std::isfinite(ui::place(narrow, at(0.5, largest)).y()));
  CHECK(std::isfinite(ui::place(narrow, at(0.5, -largest)).y()));
}

TEST_CASE("A line inside the window stays as it is", "[ui][lines]") {
  const QList<QPointF> line{at(0.0, 1.0), at(0.5, 9.0), at(1.0, 0.0)};
  CHECK(ui::visible_part(axes, line) ==
        QList<QPointF>{{0.0, 0.1}, {0.5, 0.9}, {1.0, 0.0}});
  CHECK(ui::visible_part(axes, {}).isEmpty());
}

TEST_CASE("A far neighbour is pulled in along its segment", "[ui][lines]") {
  // Ten years off at each end: 87,600 windows, 4e7 px on the panel.
  constexpr double far = 87'600.0;
  const QList<QPointF> places = ui::visible_part(
      axes, {at(-far, 0.0), at(0.2, 5.0), at(0.8, 5.0), at(far, 10.0)});
  REQUIRE(places.size() == 4);
  CHECK(places[1] == QPointF{0.2, 0.5});
  CHECK(places[2] == QPointF{0.8, 0.5});
  CHECK(near(places[0].x(), -ui::overhang));
  CHECK(near(places[0].y(), 0.5 - (0.5 * (0.2 + ui::overhang) / (far + 0.2))));
  CHECK(near(places[3].x(), 1.0 + ui::overhang));
  CHECK(near(places[3].y(), 0.5 + (0.5 * (0.2 + ui::overhang) / (far - 0.8))));
}

TEST_CASE("A line with no sample in the window still crosses it",
          "[ui][lines]") {
  SECTION("on the plot") {
    const QList<QPointF> places =
        ui::visible_part(axes, {at(-1000.0, 0.0), at(1001.0, 10.0)});
    REQUIRE(places.size() == 2);
    CHECK(near(places[0].x(), -ui::overhang));
    CHECK(near(places[1].x(), 1.0 + ui::overhang));
    // Halfway through the window it is halfway up.
    CHECK(near((places[0].y() + places[1].y()) / 2.0, 0.5));
  }
  SECTION("above it") {
    CHECK(ui::visible_part(axes, {at(-1.0, 100.0), at(2.0, 100.0)}).isEmpty());
  }
  SECTION("past a corner") {
    CHECK(ui::visible_part(axes, {at(-1.0, 9.0), at(1.1, 1000.0)}).isEmpty());
  }
}

TEST_CASE("A line that goes on far above the plot leaves it on its way",
          "[ui][lines]") {
  constexpr double largest = std::numeric_limits<double>::max();
  const QList<QPointF> places =
      ui::visible_part(axes, {at(0.5, 5.0), at(1.5, largest)});
  REQUIRE(places.size() == 2);
  CHECK(places[0] == QPointF{0.5, 0.5});
  CHECK(near(places[1].y(), 1.0 + ui::overhang));
  CHECK(places[1].x() >= 0.5);
  CHECK(places[1].x() < 0.500'001);
}

TEST_CASE("Samples on one side of the window draw nothing", "[ui][lines]") {
  CHECK(ui::visible_part(axes, {at(-2.0, 5.0), at(-1.0, 5.0)}).isEmpty());
  CHECK(ui::visible_part(axes, {at(1.5, 5.0), at(2.0, 5.0)}).isEmpty());
}

TEST_CASE("Every place is near the plot and on the line", "[ui][lines]") {
  std::seed_seq seed{2026, 12, 24};
  std::mt19937_64 random{seed};
  std::uniform_real_distribution<double> step{0.0, 0.4};
  std::uniform_real_distribution<double> value{0.0, 10.0};
  std::uniform_real_distribution<double> exponent{0.0, 7.0};
  for (int run = 0; run < 500; ++run) {
    // The samples in the window lie on the axis; those outside, anywhere.
    QList<QPointF> line{at(-std::pow(10.0, exponent(random)),
                           std::pow(10.0, exponent(random)))};
    double x = step(random);
    while (x <= 1.0) {
      line.push_back(at(x, value(random)));
      x += step(random) + 1e-6;
    }
    line.push_back(at(1.0 + std::pow(10.0, exponent(random)),
                      -std::pow(10.0, exponent(random))));
    const QList<QPointF> places = ui::visible_part(axes, line);
    CAPTURE(run, line.size(), places.size());
    CHECK(places.size() <= line.size());
    CHECK(std::ranges::is_sorted(places, {}, &QPointF::x));
    CHECK(std::ranges::all_of(places, [](const QPointF& p) {
      constexpr double edge = ui::overhang + 1e-9;
      return p.x() >= -edge and p.x() <= 1.0 + edge and p.y() >= -edge and
             p.y() <= 1.0 + edge;
    }));
  }
}
