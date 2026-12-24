// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// That the chart's parts agree on the screen (src/ui/qml/chart/ChartView.qml,
// on the GPU renderer that the application uses): at one value the label, the
// gridline and the data line meet, and the last column of a line is over its
// time tick. The labels and gridlines are items of ours, the lines Qt Graphs'.
// Label gui; tagged [graphs], so mov_ui_tests_graphs_dpr2 runs it again at a
// device pixel ratio of 2. All lengths are logical px.

#include <QColor>
#include <QImage>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>

#include "chart_view_rig.hpp"
#include "line_layer_rig.hpp"
#include "mov/core/sample.hpp"
#include "mov/test/design.hpp"

namespace chart = mov::test::chart;
namespace core = mov::core;
namespace lines = mov::test::lines;
using mov::test::chart_view::ChartViewRig;

namespace {

struct Look {
  const char* name;
  bool dark;
  bool high_contrast;
  double line_width;
};

}  // namespace

TEST_CASE("A value's label, its gridline and the line at it meet",
          "[ui][chart_view][graphs]") {
  // A day each at 0 m, 0.4 m and 0.8 m.
  chart::SeriesSpec spec = chart::gauge_specs()[0];
  spec.sample = [](std::size_t i) {
    return core::finite_or_missing(i < 240 ? 0.0 : i < 480 ? 0.4 : 0.8);
  };
  ChartViewRig rig{chart::content_from({spec})};
  for (const Look& look : {Look{.name = "light",
                                .dark = false,
                                .high_contrast = false,
                                .line_width = 2.0},
                           Look{.name = "dark",
                                .dark = true,
                                .high_contrast = false,
                                .line_width = 2.0},
                           Look{.name = "light, high contrast",
                                .dark = false,
                                .high_contrast = true,
                                .line_width = 3.0},
                           Look{.name = "dark, high contrast",
                                .dark = true,
                                .high_contrast = true,
                                .line_width = 3.0}}) {
    INFO(look.name);
    rig.set_token("dark", look.dark);
    rig.set_token("highContrast", look.high_contrast);
    rig.settle();
    const auto token = [&rig](const char* name) {
      return mov::test::token_color(rig.harness(), name);
    };
    QQuickItem* label = nullptr;
    for (QQuickItem* const item : rig.all("valueLabel")) {
      if (item->property("text").toString().toDouble() == 0.4) {
        label = item;
      }
    }
    REQUIRE(label != nullptr);
    const QRectF plot = rig.plot(0);
    const QImage image = rig.grab();
    const lines::PlotShot shot{image, plot, token("surfaceSolid")};

    // The gridline alone, on the first day; the line on the second.
    const double near_y = rig.place(*label).center().y() - plot.y();
    const lines::Stroke rule =
        shot.near({plot.width() / 6.0, near_y}, token("gridLine"));
    const lines::Stroke line =
        shot.near({plot.width() / 2.0, near_y}, token("observed"));
    CAPTURE(near_y, rule.centre, rule.width, line.centre, line.width);
    CHECK(std::abs(rule.width - 1.0) <= 0.1);
    // Most of the line covers the gridline, which it lies on.
    CHECK(std::abs(line.width - look.line_width) <= 0.6);
    CHECK(std::abs(rule.centre - line.centre) <= 0.51);

    // The digits: the first and last row of pixels with ink.
    const QRectF box = rig.place(*label);
    const lines::PlotShot text{image, box, token("surfaceSolid")};
    double top = box.height();
    double bottom = 0.0;
    for (double y = 0.5 * text.step(); y < box.height(); y += text.step()) {
      for (double x = 0.5 * text.step(); x < box.width(); x += text.step()) {
        if (text.share({x, y}, token("textSecondary")) > 0.4) {
          top = std::min(top, y - (0.5 * text.step()));
          bottom = std::max(bottom, y + (0.5 * text.step()));
        }
      }
    }
    CAPTURE(top, bottom, box.y());
    REQUIRE(bottom > top);
    CHECK(std::abs(box.y() + ((top + bottom) / 2.0) - plot.y() - line.centre) <=
          1.01);
  }
}

TEST_CASE("The day a line steps on is over its time tick",
          "[ui][chart_view][graphs]") {
  chart::SeriesSpec spec = chart::gauge_specs()[0];
  spec.sample = [](std::size_t i) {
    return core::finite_or_missing(i < 240 ? 0.1 : 0.9);
  };
  ChartViewRig rig{chart::content_from({spec})};
  const QRectF plot = rig.plot(0);
  const lines::PlotShot shot{
      rig.grab(), plot, mov::test::token_color(rig.harness(), "surfaceSolid")};
  // The step is between 23:54 and midnight of 20 December.
  const auto marks = rig.all("timeMark");
  const auto labels = rig.all("timeLabel");
  REQUIRE(marks.size() == labels.size());
  double midnight = -1.0;
  for (qsizetype i = 0; i < labels.size(); ++i) {
    if (labels[i]->property("text").toString() == QStringLiteral("Dec 20")) {
      midnight = rig.place(*marks[i]).center().x() - plot.x();
    }
  }
  REQUIRE(midnight > 0.0);
  // Midway up, between two gridlines.
  const lines::Stroke riser =
      shot.along((plot.height() / 2.0) + 6.0, midnight - 8.0, midnight + 8.0,
                 mov::test::token_color(rig.harness(), "observed"));
  CAPTURE(midnight, riser.centre, riser.width);
  CHECK(std::abs(riser.centre - midnight) <= 1.01);
}
