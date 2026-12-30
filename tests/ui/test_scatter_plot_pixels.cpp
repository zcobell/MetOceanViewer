// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What the scatter plot of high-water marks looks like on the GPU renderer that
// the application uses: each disc in its class's color where its heights are,
// the line of agreement, the regression and the band, in both themes. Label
// gui; tagged [chart_pixels], so that it runs at other device pixel ratios too.
// Also the hidden measurement of how long 10,000 marks take.

#include <QColor>
#include <QElapsedTimer>
#include <QImage>
#include <QList>
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "../app/hwm_fixtures.hpp"
#include "control_checklist.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/hwm_plot_panel.hpp"
#include "mov/app/hwm_plot_surface.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/core/hwm.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "shell_rig.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

[[nodiscard]] mov::core::HighWaterMark mark(double observed,
                                            std::optional<double> modeled) {
  mov::core::HighWaterMark made =
      app::mark_at({.lat = 30.4, .lon = -87.0}, modeled);
  made.observed = app::metres(observed);
  return made;
}

[[nodiscard]] bool alike(const QColor& a, const QColor& b) {
  constexpr int tolerance = 14;
  return std::abs(a.red() - b.red()) <= tolerance and
         std::abs(a.green() - b.green()) <= tolerance and
         std::abs(a.blue() - b.blue()) <= tolerance;
}

/// `top`, which may be transparent, over `under`.
[[nodiscard]] QColor over(const QColor& top, const QColor& under) {
  const auto mixed = [a = top.alphaF()](float t, float u) {
    return (a * t) + ((1.0F - a) * u);
  };
  return QColor::fromRgbF(mixed(top.redF(), under.redF()),
                          mixed(top.greenF(), under.greenF()),
                          mixed(top.blueF(), under.blueF()));
}

}  // namespace

TEST_CASE("The scatter plot draws the marks, the lines and the band",
          "[ui][scatter_plot][chart_pixels]") {
  const bool dark = GENERATE(false, true);
  CAPTURE(dark);
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  mov::app::AppState& state = rig.state();
  state.appearance()->setTheme(dark ? mov::app::Appearance::Theme::Dark
                                    : mov::app::Appearance::Theme::Light);
  // Errors of +1, +1 and +1.5 m, and a dry one: a regression of slope 1.54
  // through zero and a band from 0.59 to 1.74 m above the diagonal, on axes
  // from 0 to 5 m.
  const auto id = app::add_marks(*state.projectLayers(), QStringLiteral("Ivan"),
                                 {mark(1.0, 2.0), mark(2.0, 3.0),
                                  mark(3.0, 4.5), mark(4.0, std::nullopt)});
  state.hwmPlot()->open(id);
  QQuickItem* const frame = item_named(rig.harness, "detailsFrame");
  const QQuickItem* const square = item_in(*frame, "plotSquare");
  REQUIRE(square != nullptr);
  REQUIRE(drive_until([&] { return square->width() > 200.0; }, 5s));
  REQUIRE(state.hwmPlot()->lines().ticks.back().text == "5");

  const auto color = [&rig](const char* name) {
    return token(rig.harness, name).value<QColor>();
  };
  const auto ramp = token(rig.harness, "hwmClasses").value<QList<QColor>>();
  REQUIRE(ramp.size() == 8);
  QImage shot;
  // Whether `wanted` is within `reach` device pixels of the place of those
  // heights.
  const auto shows = [&](double observed, double modeled, const QColor& wanted,
                         int reach) {
    const QPointF at =
        square->mapToScene({square->width() * observed / 5.0,
                            square->height() * (1.0 - (modeled / 5.0))}) *
        shot.devicePixelRatio();
    const auto near = std::views::iota(-reach, reach + 1);
    return std::ranges::any_of(near, [&](int dy) {
      return std::ranges::any_of(near, [&](int dx) {
        return alike(shot.pixelColor(at.toPoint() + QPoint{dx, dy}), wanted);
      });
    });
  };
  const QColor surface = color("surfaceSolid");
  const auto drawn = [&] {
    shot = rig.harness.window().grabWindow();
    return not shot.isNull() and shows(1.0, 2.0, ramp[6], 0);
  };
  REQUIRE(drive_until(drawn, 10s));
  CHECK(shows(2.0, 3.0, ramp[6], 0));
  CHECK(shows(3.0, 4.5, ramp[7], 0));
  // The edge round a disc.
  CHECK(shows(2.0, 3.0, color("hwmEdge"), 8));
  // The dry mark is nowhere, on either axis.
  CHECK(shows(4.0, 0.3, surface, 0));

  CHECK(shows(4.55, 4.55, color("textSecondary"), 2));
  CHECK(shows(2.55, 3.92, color("textAccent"), 2));
  // In the band, and under it.
  CHECK(shows(0.7, 1.7, over(color("accentSoft"), surface), 0));
  CHECK(shows(4.6, 1.5, surface, 0));

  // The mark pointed at has a ring round it.
  state.hwmPlot()->step(mov::app::HwmPlotPanel::Step::Last);
  CHECK(drive_until(
      [&] {
        shot = rig.harness.window().grabWindow();
        return shows(3.0, 4.5, color("hoverRing"), 14);
      },
      5s));
}

// Hidden: run it by name on a release build. How long 10,000 marks take from
// the call that opens the plot to the second frame after it, and for each new
// band after that.
TEST_CASE("Time to draw a scatter plot of 10,000 marks",
          "[.][benchmark][scatter_plot_time]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  std::vector<mov::core::HighWaterMark> marks;
  marks.reserve(10'000);
  std::ranges::transform(
      std::views::iota(0, 10'000), std::back_inserter(marks), [](int i) {
        const double observed = 0.5 + (4.0 * i / 10'000.0);
        return mark(observed, observed + (1.6 * std::sin(1.7 * i)));
      });
  const auto id = app::add_marks(*rig.state().projectLayers(),
                                 QStringLiteral("Many"), std::move(marks));
  mov::app::HwmPlotPanel& panel = *rig.state().hwmPlot();
  int frames = 0;
  QObject::connect(
      &rig.harness.window(), &QQuickWindow::frameSwapped, &rig.harness.window(),
      [&frames] { ++frames; }, Qt::QueuedConnection);
  const auto timed = [&](const char* what, const auto& change) {
    frames = 0;
    QElapsedTimer since;
    since.start();
    change();
    const auto call = since.elapsed();
    rig.harness.window().update();
    REQUIRE(drive_until([&] { return frames >= 2; }, 30s));
    WARN(what << ": call " << call << " ms, two frames after "
              << since.elapsed() << " ms");
  };
  timed("open", [&] { panel.open(id); });
  REQUIRE(drive_until([&] { return not panel.card()->discs().isEmpty(); }, 5s));
  timed("the frames after", [] {});
  timed("other band", [&] { panel.setBand(3); });
  timed("mark pointed at",
        [&] { panel.step(mov::app::HwmPlotPanel::Step::Right); });
}
