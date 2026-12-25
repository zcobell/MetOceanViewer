// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// That the chart's parts agree on the screen (src/ui/qml/chart/ChartView.qml,
// on the GPU renderer that the application uses): at one value the label, the
// gridline and the data line meet, and a line steps over its time tick. The
// labels, gridlines and marks are items, the lines a Shape's. A wrong scale
// shows most near the ends of the axes, so both tests look there. Label gui;
// tagged [chart_pixels], so mov_ui_tests_chart_dpr1_25, _dpr1_5 and _dpr2 run
// it again at those device pixel ratios. All lengths are logical px.

#include <QColor>
#include <QDir>
#include <QImage>
#include <QList>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <vector>

#include "chart_view_rig.hpp"
#include "line_layer_rig.hpp"
#include "mov/core/sample.hpp"
#include "mov/test/design.hpp"
#include "mov/test/must.hpp"

namespace chart = mov::test::chart;
namespace core = mov::core;
namespace lines = mov::test::lines;
using Catch::Matchers::WithinAbs;
using mov::test::chart_view::ChartViewRig;
using namespace std::chrono_literals;

namespace {

struct Look {
  const char* name;
  bool dark;
  bool high_contrast;
  double line_width;
};

/// A rule of 1 px in the device's: whole pixels, one at least.
[[nodiscard]] double rule_width(double ratio) {
  return std::max(1.0, std::round(ratio)) / ratio;
}

/// The shown item named `name` whose text is `text`.
[[nodiscard]] QQuickItem& with_text(ChartViewRig& rig, const char* name,
                                    const char* text) {
  const QList<QQuickItem*> items = rig.all(name);
  const auto found = std::ranges::find_if(items, [&](const QQuickItem* item) {
    return item->property("text").toString() == QLatin1String{text};
  });
  INFO(name << " " << text);
  REQUIRE(found != items.end());
  return **found;
}

}  // namespace

TEST_CASE("A value's label, its gridline and the line at it meet",
          "[ui][chart_view][chart_pixels]") {
  // A day each at the values of the lowest, a middle and the highest gridline.
  struct Day {
    const char* label;
    double value;
    // Where the line runs, and where the gridline has no line over it: as
    // shares of the plot's width.
    double line_at;
    double rule_at;
  };
  constexpr std::array days{
      Day{.label = "0.0", .value = 0.0, .line_at = 0.2, .rule_at = 0.5},
      Day{.label = "0.4", .value = 0.4, .line_at = 0.5, .rule_at = 0.8},
      Day{.label = "1.0", .value = 1.0, .line_at = 0.8, .rule_at = 0.2}};
  chart::SeriesSpec spec = chart::gauge_specs()[0];
  spec.sample = [&days](std::size_t i) {
    return core::finite_or_missing(
        days.at(std::min<std::size_t>(i / 240, 2)).value);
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
    const QRectF plot = rig.plot(0);
    const QImage image = rig.grab();
    const lines::PlotShot shot{image, plot, token("surfaceSolid")};
    for (const Day& day : days) {
      const QRectF box = rig.place(with_text(rig, "valueLabel", day.label));
      const double near_y = box.center().y() - plot.y();
      // Short of the axis line under the plot.
      constexpr double reach = 5.0;
      const lines::Stroke rule = shot.near({plot.width() * day.rule_at, near_y},
                                           token("gridLine"), reach);
      const lines::Stroke line = shot.near({plot.width() * day.line_at, near_y},
                                           token("observed"), reach);
      CAPTURE(day.label, near_y, rule.centre, rule.width, line.centre,
              line.width);
      CHECK_THAT(rule.width,
                 WithinAbs(rule_width(image.devicePixelRatio()), 0.1));
      // Most of the line covers the gridline, which it lies on.
      CHECK_THAT(line.width, WithinAbs(look.line_width, 0.6));
      CHECK_THAT(rule.centre, WithinAbs(line.centre, 0.51));

      const auto [top, bottom] = mov::test::must(
          lines::PlotShot{image, box, token("surfaceSolid")}.rows_of(
              token("textSecondary")));
      CHECK_THAT(box.y() + ((top + bottom) / 2.0) - plot.y(),
                 WithinAbs(line.centre, 1.01));
    }
  }
}

TEST_CASE("A line steps over its time ticks, near both ends of the window",
          "[ui][chart_view][chart_pixels]") {
  // Up at noon of the first day, down at noon of the third.
  chart::SeriesSpec spec = chart::gauge_specs()[0];
  spec.sample = [](std::size_t i) {
    return core::finite_or_missing(i >= 120 and i < 600 ? 0.9 : 0.1);
  };
  ChartViewRig rig{chart::content_from({spec})};
  const QRectF plot = rig.plot(0);
  const lines::PlotShot shot{
      rig.grab(), plot, mov::test::token_color(rig.harness(), "surfaceSolid")};
  const QColor mark_ink = mov::test::token_color(rig.harness(), "axisLine");
  const QColor line_ink = mov::test::token_color(rig.harness(), "observed");

  int noons = 0;
  for (QQuickItem* const label : rig.all("timeLabel")) {
    const QString text = label->property("text").toString();
    const QRectF mark =
        rig.place(*mov::test::item_in(*label->parentItem(), "timeMark"));
    const double x = mark.center().x() - plot.x();
    CAPTURE(text.toStdString(), noons, x);
    if (x > 8.0 and x < plot.width() - 8.0) {
      // The mark is painted, under the axis' own line.
      const lines::Stroke painted =
          shot.along(plot.height() + 3.0, x - 6.0, x + 6.0, mark_ink);
      CHECK_THAT(painted.centre, WithinAbs(x, 0.51));
      CHECK_THAT(painted.width, WithinAbs(rule_width(1.0 / shot.step()), 0.1));
    }
    if (text != QStringLiteral("12:00")) {
      continue;
    }
    ++noons;
    if (noons == 2) {
      continue;
    }
    // Midway up, between two gridlines.
    const lines::Stroke riser =
        shot.along((plot.height() / 2.0) + 6.0, x - 8.0, x + 8.0, line_ink);
    CAPTURE(riser.centre, riser.width);
    CHECK(riser.width > 1.0);
    CHECK_THAT(riser.centre, WithinAbs(x, 1.01));
  }
  CHECK(noons == 3);
}

TEST_CASE("The chart card is saved for review",
          "[ui][chart_view][chart_pixels]") {
  // A tide with weather and a little noise: 30 days of 6 minutes, and 60 days
  // of a minute, where every column has many samples.
  const auto gauge = [](std::chrono::minutes step, std::size_t count) {
    std::vector<chart::SeriesSpec> specs = chart::gauge_specs();
    for (std::size_t k = 0; k < specs.size(); ++k) {
      const double tide = k == chart::gauge::residual ? 0.0 : 0.4;
      const double weather = k == chart::gauge::predicted ? 0.0 : 0.12;
      specs[k].step = step;
      specs[k].count = count;
      specs[k].sample = [=](std::size_t i) {
        const double days = static_cast<double>(i) *
                            static_cast<double>(step.count()) / 1'440.0;
        const double noise = static_cast<double>((i * 7919) % 101) / 101.0;
        return core::finite_or_missing(
            (tide * std::sin(days * 12.14)) +
            (weather * (std::sin(days * 0.7) + (0.2 * noise))));
      };
    }
    return chart::content_from(specs);
  };
  const QDir dir{QStringLiteral(MOV_SCREENSHOT_DIR)};
  REQUIRE(dir.mkpath(QStringLiteral(".")));
  for (const bool dense : {false, true}) {
    ChartViewRig rig{dense ? gauge(1min, 86'400) : gauge(6min, 7'200)};
    for (int series = 0; series < 3; ++series) {
      rig.chart().setVisible(series, true);
    }
    for (const bool dark : {false, true}) {
      rig.set_token("dark", dark);
      rig.settle();
      const QImage image = rig.grab();
      REQUIRE(image.save(dir.filePath(
          QStringLiteral("chart-card-%1-%2@%3x.png")
              .arg(dense ? QStringLiteral("dense") : QStringLiteral("30-days"),
                   dark ? QStringLiteral("dark") : QStringLiteral("light"))
              .arg(image.devicePixelRatio()))));
    }
  }
}
