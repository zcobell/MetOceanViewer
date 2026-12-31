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
#include <QSizeF>
#include <QString>
#include <QtCore/QtTypes>
#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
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
#include "mov/app/hwm_plot_types.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/total_size.hpp"
#include "mov/test/must.hpp"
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

namespace {

/// How long a change takes until a frame that has it is on the screen. A frame
/// may be under way when the change is made, so each change waits for the
/// window to be idle, and only a frame counts whose sync, in which the scene
/// graph takes over what the items hold, came after the change.
class FrameWatch {
 public:
  explicit FrameWatch(QQuickWindow& window) : window_{window} {
    clock_.start();
    // Both direct, on the thread that draws, which the GUI thread waits for
    // during a sync: so `there_` may ask the application's objects.
    QObject::connect(
        &window, &QQuickWindow::beforeSynchronizing, &window,
        [this] {
          if (stage_ == Stage::made and there_()) {
            stage_ = Stage::synced;
            sync_.start();
          }
        },
        Qt::DirectConnection);
    QObject::connect(
        &window, &QQuickWindow::afterSynchronizing, &window,
        [this] {
          if (stage_ == Stage::synced and not sync_ms_) {
            sync_ms_ = milliseconds_of(sync_);
          }
        },
        Qt::DirectConnection);
    QObject::connect(
        &window, &QQuickWindow::frameSwapped, &window,
        [this] {
          last_frame_ms_ = clock_.elapsed();
          if (stage_ == Stage::synced) {
            seen_ms_ = milliseconds_of(since_);
            stage_ = Stage::seen;
          }
        },
        Qt::DirectConnection);
  }

  /// Makes `change`, and waits for the first frame that has it: `there` says
  /// whether what the change leads to has come.
  void time(
      const char* what, const std::function<void()>& change,
      std::function<bool()> there = [] { return true; }) {
    last_frame_ms_ = clock_.elapsed();
    REQUIRE(drive_until(
        [this] { return clock_.elapsed() - last_frame_ms_ > 500; }, 60s));
    there_ = std::move(there);
    sync_ms_.reset();
    since_.start();
    change();
    const double call_ms = milliseconds_of(since_);
    stage_ = Stage::made;
    window_.update();
    REQUIRE(drive_until([this] { return stage_ == Stage::seen; }, 60s));
    WARN(what << ": call " << call_ms << " ms, sync " << must(sync_ms_)
              << " ms, seen after " << seen_ms_ << " ms");
    stage_ = Stage::idle;
  }

 private:
  enum class Stage : std::uint8_t { idle, made, synced, seen };

  [[nodiscard]] static double milliseconds_of(const QElapsedTimer& timer) {
    return static_cast<double>(timer.nsecsElapsed()) / 1e6;
  }

  QQuickWindow& window_;
  std::atomic<Stage> stage_ = Stage::idle;
  std::function<bool()> there_;
  QElapsedTimer since_;
  QElapsedTimer sync_;
  QElapsedTimer clock_;
  std::atomic<qint64> last_frame_ms_ = 0;
  std::optional<double> sync_ms_;
  double seen_ms_ = 0.0;
};

}  // namespace

// Hidden: run it by name on a Release build. How long 10,000 marks take: what
// the call that makes a change takes on the GUI thread, the sync of the first
// frame that has it, which the GUI thread waits for, and when that is seen.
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
  QQuickWindow& window = rig.harness.window();
  FrameWatch watch{window};
  const auto discs_in = [](const mov::app::HwmPlotSurface& surface) {
    return mov::core::total_size(
        surface.discs() |
        std::views::transform(&mov::app::HwmPlotDiscs::centers));
  };
  watch.time(
      "open", [&] { panel.open(id); },
      [&] { return not panel.card()->discs().isEmpty(); });
  WARN(discs_in(*panel.card()) << " discs, " << panel.card()->side() << " px");
  watch.time("other band", [&] { panel.setBand(3); });
  watch.time("mark pointed at",
             [&] { panel.step(mov::app::HwmPlotPanel::Step::Right); });

  QQuickItem& frame = *item_named(rig.harness, "detailsFrame");
  watch.time(
      "expand", [&] { rig.harness.click(*item_in(frame, "expandButton")); },
      [&] { return not panel.expanded()->discs().isEmpty(); });
  REQUIRE(wait_until_opened(*popup_named(rig.harness, "expandedPlotDialog")));
  WARN(discs_in(*panel.expanded())
       << " discs, " << panel.expanded()->side() << " px");
  // The shell, as the harness's window does not size it. In both directions, as
  // either may be the one that limits the square.
  auto* const shell = qobject_cast<QQuickItem*>(&rig.shell());
  REQUIRE(shell != nullptr);
  for (int again = 0; again < 3; ++again) {
    const double before = panel.expanded()->side();
    watch.time(
        "resized", [&] { shell->setSize(shell->size() - QSizeF{40.0, 40.0}); },
        [&, before] { return panel.expanded()->side() != before; });
  }
}
