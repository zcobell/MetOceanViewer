// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The timers that give the chart one drawing a frame
// (mov/ui/chart/frame_timers.hpp). The timers under them are ManualTime's,
// which this file seldom moves: what fires without that, a frame has fired.

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QObject>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "../app/chart_test_support.hpp"
#include "control_checklist.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/timer.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/ui/chart/frame_timers.hpp"

namespace app = mov::app;
namespace chart = mov::test::chart;
using mov::test::ManualTime;
using mov::test::QuickHarness;
using mov::test::require_loaded;
using mov::ui::FrameTimerSource;
using namespace std::chrono_literals;

namespace {

/// A window whose frames end the delays: red at first.
class Framed {
 public:
  Framed() {
    static_cast<void>(require_loaded(harness_.load_source(
        "import QtQuick\n"
        "Rectangle { width: 40; height: 40; color: '#ff0000' }")));
    REQUIRE(harness_.expose());
    static_cast<void>(frame());
    timers_.follow(harness_.window());
  }

  [[nodiscard]] ManualTime& time() noexcept { return time_; }
  [[nodiscard]] FrameTimerSource& timers() noexcept { return timers_; }
  [[nodiscard]] QQuickWindow& window() { return harness_.window(); }
  [[nodiscard]] QObject& rectangle() { return harness_.root(); }

  /// Draws a frame, without a turn of the event loop.
  [[nodiscard]] QImage frame() { return harness_.window().grabWindow(); }

 private:
  ManualTime time_{chart::t0};
  FrameTimerSource timers_{time_};
  QuickHarness harness_;
};

}  // namespace

TEST_CASE("A zero delay ends in the next frame, which shows what came of it",
          "[ui][frame_timers]") {
  Framed framed;
  int fired = 0;
  const auto timer = framed.timers().make_timer([&] {
    ++fired;
    framed.rectangle().setProperty("color", QColor{Qt::blue});
  });

  timer->start(0ms);
  CHECK(timer->active());
  CHECK(fired == 0);
  const QImage shown = framed.frame();
  CHECK(fired == 1);
  CHECK_FALSE(timer->active());
  CHECK(shown.pixelColor(20, 20) == QColor{Qt::blue});

  static_cast<void>(framed.frame());
  framed.time().advance(1s);
  CHECK(fired == 1);
}

TEST_CASE("Only the last start of a frame's timer fires",
          "[ui][frame_timers]") {
  Framed framed;
  int fired = 0;
  const auto timer = framed.timers().make_timer([&] { ++fired; });

  for (int i = 0; i < 3; ++i) {
    timer->start(0ms);
  }
  static_cast<void>(framed.frame());
  CHECK(fired == 1);

  SECTION("Stopped") {
    timer->start(0ms);
    timer->stop();
    CHECK_FALSE(timer->active());
  }
  SECTION("Started again with a delay") {
    timer->start(0ms);
    timer->start(5s);
    CHECK(timer->active());
  }
  static_cast<void>(framed.frame());
  framed.time().advance(1s);
  CHECK(fired == 1);
}

TEST_CASE("A delay that is not zero is not the frames'", "[ui][frame_timers]") {
  Framed framed;
  int fired = 0;
  const auto timer = framed.timers().make_timer([&] { ++fired; });

  timer->start(500ms);
  static_cast<void>(framed.frame());
  framed.time().advance(499ms);
  CHECK(fired == 0);
  framed.time().advance(1ms);
  CHECK(fired == 1);
}

TEST_CASE("A start from the callback ends in the same frame",
          "[ui][frame_timers]") {
  Framed framed;
  int fired = 0;
  std::unique_ptr<app::Timer> timer;
  timer = framed.timers().make_timer([&] {
    if (++fired < 3) {
      timer->start(0ms);
    }
  });

  timer->start(0ms);
  static_cast<void>(framed.frame());
  CHECK(fired == 3);
}

TEST_CASE("A callback that never settles leaves the rest to the next frame",
          "[ui][frame_timers]") {
  Framed framed;
  int fired = 0;
  std::unique_ptr<app::Timer> timer;
  timer = framed.timers().make_timer([&] {
    ++fired;
    timer->start(0ms);
  });

  const mov::test::MessageCapture messages;
  timer->start(0ms);
  static_cast<void>(framed.frame());
  CHECK(fired == 8);
  CHECK(timer->active());
  // The event loop turns between the frames, which go on.
  REQUIRE(mov::test::drive_until([&] { return fired >= 24; }, 5s));
  CHECK(fired % 8 == 0);
  timer->stop();
  CHECK(std::ranges::count_if(messages.messages(), [](const std::string& m) {
          return m.contains("start each other again");
        }) == 1);
}

TEST_CASE("Frames that follow each other have eight rounds each",
          "[ui][frame_timers]") {
  Framed framed;
  int fired = 0;
  const auto timer = framed.timers().make_timer([&] { ++fired; });
  const mov::test::MessageCapture messages;
  // Without a turn of the event loop between them.
  for (int i = 0; i < 20; ++i) {
    timer->start(0ms);
    static_cast<void>(framed.frame());
  }
  CHECK(fired == 20);
  CHECK_FALSE(messages.any_contains("start each other again"));
}

TEST_CASE("A frame's callback may destroy timers", "[ui][frame_timers]") {
  Framed framed;
  int fired = 0;
  std::unique_ptr<app::Timer> first;
  std::unique_ptr<app::Timer> second;
  first = framed.timers().make_timer([&] {
    ++fired;
    first.reset();
    second.reset();
  });
  second = framed.timers().make_timer([&] { ++fired; });

  first->start(0ms);
  second->start(0ms);
  static_cast<void>(framed.frame());
  CHECK(fired == 1);
}

TEST_CASE("Without frames a zero delay is a plain one", "[ui][frame_timers]") {
  int fired = 0;
  SECTION("No window yet, and the source gone before its timer") {
    ManualTime time{chart::t0};
    std::optional<FrameTimerSource> timers{time};
    const auto timer = timers->make_timer([&] { ++fired; });
    timer->start(0ms);
    time.advance(0ms);
    CHECK(fired == 1);
    timers.reset();
    timer->start(0ms);
    time.advance(0ms);
    CHECK(fired == 2);
  }
  SECTION("A hidden window") {
    Framed framed;
    const auto timer = framed.timers().make_timer([&] { ++fired; });
    framed.window().hide();
    REQUIRE(mov::test::drive_until(
        [&] { return not framed.window().isExposed(); }, 5s));
    timer->start(0ms);
    framed.time().advance(0ms);
    CHECK(fired == 1);
  }
  SECTION("A window that is gone") {
    ManualTime time{chart::t0};
    FrameTimerSource timers{time};
    const auto timer = timers.make_timer([&] { ++fired; });
    {
      QQuickWindow window;
      timers.follow(window);
    }
    timer->start(0ms);
    time.advance(0ms);
    CHECK(fired == 1);
  }
}

// macOS and Windows stop the frames of a window that is covered, which may
// still count as exposed.
TEST_CASE(
    "A window that draws nothing holds a zero delay up for a tenth of a "
    "second at most",
    "[ui][frame_timers]") {
  Framed framed;
  int fired = 0;
  const auto timer = framed.timers().make_timer([&] { ++fired; });

  timer->start(0ms);
  framed.time().advance(FrameTimerSource::longest_wait - 1ms);
  CHECK(fired == 0);
  framed.time().advance(1ms);
  CHECK(fired == 1);
  static_cast<void>(framed.frame());
  CHECK(fired == 1);
}

TEST_CASE("The chart draws once a frame, whatever moved it",
          "[ui][frame_timers][chart_view]") {
  ManualTime time{chart::t0 + 72h};
  FrameTimerSource timers{time};
  app::Chart gauge{time, timers};
  gauge.set_content(chart::content_from(chart::gauge_specs()), app::Reset{});
  app::ChartSurface& surface = *gauge.panel();
  QuickHarness harness;
  static_cast<void>(require_loaded(harness.load(
      QStringLiteral("MetOceanViewer"), QStringLiteral("ChartView"),
      {{QStringLiteral("chart"),
        QVariant::fromValue(static_cast<QObject*>(&gauge))},
       {QStringLiteral("surface"),
        QVariant::fromValue(static_cast<QObject*>(&surface))},
       {QStringLiteral("width"), 440}})));
  REQUIRE(harness.expose());
  timers.follow(harness.window());

  time.advance(0ms);  // the turn asked for while there was no window

  // The view's first frame: the surface's drawing, the gutter it asks for and
  // the drawing for that are all in it.
  gauge.set_content(chart::content_from(chart::gauge_specs()), app::Reset{});
  static_cast<void>(harness.window().grabWindow());
  CHECK_FALSE(surface.panes()->rowCount({}) == 0);
  CHECK(harness.root().property("plotWidth").toDouble() > 0.0);
  static_cast<void>(surface.take_costs());
  static_cast<void>(harness.window().grabWindow());
  CHECK(surface.take_costs().drawings == 0);

  gauge.zoomAt(0.5, 0.25);
  static_cast<void>(harness.window().grabWindow());
  static_cast<void>(surface.take_costs());
  // Eight moves of a mouse between two frames.
  for (int move = 1; move <= 8; ++move) {
    gauge.panBy(0.01);
    surface.setHover(0.1 * move);
    // As the overview's brush does.
    const auto hours = [move](int h) {
      return (chart::t0 + std::chrono::hours{h + move})
          .time_since_epoch()
          .count();
    };
    gauge.panStartTo(hours(20));
    gauge.setWindowStart(hours(10));
    gauge.setWindowEnd(hours(40));
  }
  static_cast<void>(harness.window().grabWindow());
  const app::SurfaceCosts costs = surface.take_costs();
  CHECK(costs.drawings == 1);
  CHECK(costs.readouts == 1);
  CHECK(surface.cursor().shown);
}
