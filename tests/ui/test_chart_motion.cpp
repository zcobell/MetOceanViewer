// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What moves in a chart, and what does not (docs/chart-design.md §7.1,
// decision 144). The clock of the animations is the test's. The changes that
// fade a picture of the old view need the GPU renderer:
// test_chart_motion_pixels.cpp.

#include <QList>
#include <QMetaObject>
#include <QPointF>
#include <QQuickItem>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

#include "chart_view_rig.hpp"
#include "control_checklist.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/details.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/test/manual_animation.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "shell_rig.hpp"
#include "station_rig.hpp"

namespace app = mov::app;
namespace chart = mov::test::chart;
using Catch::Matchers::WithinAbs;
using mov::test::item_named;
using mov::test::ManualAnimation;
using mov::test::chart_view::ChartViewRig;
using mov::test::chart_view::whole_gauge;
using namespace std::chrono_literals;

namespace {

/// How far the house easing (OutCubic) has come after `at` of 300 ms.
double eased(std::chrono::milliseconds at) {
  const std::chrono::duration<double> left = 300ms - at;
  return 1.0 - std::pow(left / 300ms, 3);
}

/// How much of a new line shows after `at` of 800 ms (InOutQuad).
double drawn(std::chrono::milliseconds at) {
  const double share = std::chrono::duration<double>{at} / 800ms;
  return share < 0.5 ? 2.0 * share * share
                     : 1.0 - (2.0 * (1.0 - share) * (1.0 - share));
}

/// Checks that `come`, a share of the way, is where 300 ms have it after `at`.
void check_come(double come, std::chrono::milliseconds at) {
  CHECK(come > eased(at) - 0.02);
  CHECK(come < eased(at + ManualAnimation::slack) + 0.02);
}

/// A settled chart in which things may move from now on.
struct Rig {
  Rig() { chart_view.harness().set_motion(true); }

  [[nodiscard]] app::Chart& chart() { return chart_view.chart(); }
  /// Shows `content` as new data of `debut`.
  void land(const app::ChartContent& content, app::Debut debut) {
    chart().set_content(content.with_debut(debut), app::Reset{});
    chart_view.settle();
  }
  /// How much of each line of a pane shows, as shares of the plot's width.
  [[nodiscard]] std::vector<double> shares(int row = 0) {
    const double plot = chart_view.plot(row).width();
    std::vector<double> out;
    for (const QQuickItem* const line :
         ChartViewRig::all(chart_view.pane(row), "seriesReveal")) {
      out.push_back(line->width() / plot);
    }
    return out;
  }
  /// Whether every line of the first pane shows whole.
  [[nodiscard]] bool whole() {
    return not shares().empty() and
           std::ranges::all_of(shares(), [](double s) { return s == 1.0; });
  }

  // The clock first: animations take the one there is as they start.
  ManualAnimation clock;
  ChartViewRig chart_view{whole_gauge()};
};

/// A pixel of the narrowest plot here, as a share of its width.
constexpr double pixel = 0.003;

}  // namespace

TEST_CASE("New data's lines draw in from the left, over all else at once",
          "[ui][chart_motion]") {
  Rig rig;
  rig.land(whole_gauge(), rig.chart().new_debut());
  REQUIRE(rig.shares() == std::vector{0.0, 0.0});
  // The axes are those of the whole.
  CHECK_FALSE(rig.chart_view.all("valueLabel").isEmpty());
  CHECK(rig.chart_view.all("timeAxis").size() == 1);

  for (const auto at : {200ms, 400ms, 600ms}) {
    rig.clock.pass(200ms);
    for (const double share : rig.shares()) {
      CHECK(share > drawn(at) - 0.02);
      CHECK(share < drawn(at + ManualAnimation::slack) + 0.02);
    }
    // All panes' alike.
    CHECK_THAT(rig.shares(1).front(), WithinAbs(rig.shares(0).front(), 0.001));
  }
  // No frame of the surface: the lines are laid out once.
  CHECK(rig.chart_view.turn() == 0);
  rig.clock.pass(210ms);
  CHECK(rig.whole());
  CHECK_FALSE(rig.chart_view.all("seriesReveal").front()->clip());
}

TEST_CASE("A line that lands meanwhile leaves the others alone",
          "[ui][chart_motion]") {
  Rig rig;
  const app::Debut first = rig.chart().new_debut();
  const auto both = [&](std::optional<app::Debut> second) {
    auto observed =
        chart::chart_series(chart::gauge_specs()[chart::gauge::observed],
                            chart::station("8729840"));
    observed.debut = first;
    std::vector<app::ChartSeries> series{std::move(observed)};
    if (second) {
      auto other =
          chart::chart_series(chart::gauge_specs()[chart::gauge::observed],
                              chart::station("8735180"));
      other.debut = second;
      series.push_back(std::move(other));
    }
    return chart::content_of(std::move(series));
  };
  rig.chart().set_content(both(std::nullopt), app::Reset{});
  rig.chart_view.settle();
  rig.clock.pass(400ms);
  const double before = rig.shares().front();
  REQUIRE(before > 0.4);
  REQUIRE(before < 1.0);

  rig.chart().set_content(both(rig.chart().new_debut()), app::Reset{});
  rig.chart_view.settle();
  REQUIRE(rig.shares().size() == 2);
  CHECK_THAT(rig.shares()[0], WithinAbs(before, pixel));
  CHECK(rig.shares()[1] == 0.0);
  rig.clock.pass(410ms);
  CHECK(rig.shares()[0] == 1.0);
  CHECK(rig.shares()[1] < 1.0);
  rig.clock.pass(400ms);
  CHECK(rig.whole());
}

TEST_CASE("Data that replace a chart on the way draw in from their start",
          "[ui][chart_motion]") {
  Rig rig;
  rig.land(whole_gauge(), rig.chart().new_debut());
  rig.clock.pass(400ms);
  REQUIRE(rig.shares().front() > 0.4);
  rig.land(whole_gauge(), rig.chart().new_debut());
  CHECK(rig.shares() == std::vector{0.0, 0.0});
  // The first one's end is not theirs.
  rig.clock.pass(410ms);
  CHECK(rig.shares().front() > 0.4);
  CHECK(rig.shares().front() < 0.7);
  rig.clock.pass(400ms);
  CHECK(rig.whole());
}

TEST_CASE("Nothing else draws lines in", "[ui][chart_motion]") {
  Rig rig;
  const app::Debut debut = rig.chart().new_debut();
  rig.land(whole_gauge(), debut);
  rig.clock.pass(810ms);
  REQUIRE(rig.whole());

  SECTION("a zoom and a pan") {
    rig.chart().zoomAt(0.5, 0.5);
    rig.chart().panBy(0.2);
    REQUIRE_FALSE(mov::test::must(rig.chart().viewport()).at_full_span());
  }
  SECTION("another width") {
    const double before = rig.chart_view.plot(0).width();
    rig.chart_view.view().setWidth(380);
    rig.chart_view.settle();
    REQUIRE(rig.chart_view.plot(0).width() < before);
  }
  SECTION("another theme") { rig.chart_view.set_token("dark", true); }
  SECTION("the same data in another form") { rig.land(whole_gauge(), debut); }
  SECTION("a series hidden and shown again") {
    rig.chart().setVisible(chart::gauge::predicted, false);
    rig.chart_view.settle();
    REQUIRE(rig.shares().size() == 1);
    rig.chart().setVisible(chart::gauge::predicted, true);
  }
  rig.chart_view.settle();
  CHECK(rig.whole());
}

TEST_CASE("Without motion new data are there at once", "[ui][chart_motion]") {
  Rig rig;
  rig.chart_view.harness().set_motion(false);
  rig.land(whole_gauge(), rig.chart().new_debut());
  CHECK(rig.whole());
  // Nor do they draw in later.
  rig.chart_view.harness().set_motion(true);
  CHECK(rig.whole());
}

TEST_CASE("Lines wait for someone who looks", "[ui][chart_motion]") {
  Rig rig;
  rig.chart_view.view().setVisible(false);
  rig.chart().set_content(whole_gauge().with_debut(rig.chart().new_debut()),
                          app::Reset{});
  rig.clock.pass(400ms);
  CHECK(rig.chart().unseenDebuts().size() == 1);
  rig.chart_view.view().setVisible(true);
  rig.chart_view.settle();
  CHECK(rig.shares() == std::vector{0.0, 0.0});
  CHECK(rig.chart().unseenDebuts().isEmpty());
}

TEST_CASE("A pane that comes fades into the room made for it",
          "[ui][chart_motion]") {
  Rig rig;
  rig.chart_view.harness().set_motion(false);
  rig.chart().setVisible(chart::gauge::residual, false);
  rig.chart_view.settle();
  const double low = rig.chart_view.view().implicitHeight();
  rig.chart_view.harness().set_motion(true);

  rig.chart().setVisible(chart::gauge::residual, true);
  rig.chart_view.settle();
  // Its room and its line at once; it is still to appear.
  CHECK(rig.chart_view.view().implicitHeight() - low == 130.0);
  CHECK(rig.shares(1) == std::vector{1.0});
  const QQuickItem& pane = rig.chart_view.pane(1);
  CHECK(pane.opacity() == 0.0);
  rig.clock.pass(60ms);
  CHECK(pane.opacity() == 0.0);
  rig.clock.pass(100ms);
  CHECK(pane.opacity() > 0.0);
  CHECK(pane.opacity() < 1.0);
  rig.clock.pass(150ms);
  CHECK(pane.opacity() == 1.0);
  CHECK(rig.chart_view.pane(0).opacity() == 1.0);
}

TEST_CASE("The zoom pill glides to the whole span and ends exactly there",
          "[ui][chart_motion]") {
  Rig rig;
  rig.chart().zoomAt(0.3, 0.1);
  rig.chart_view.settle();
  const auto width = [&rig] {
    const auto window = mov::test::must(rig.chart().viewport()).window();
    return window.end() - window.begin();
  };
  const auto start = width();
  rig.chart_view.harness().click(*rig.chart_view.all("zoomPill").front());
  rig.clock.pass(50ms);
  CHECK(width() > start);
  CHECK_FALSE(mov::test::must(rig.chart().viewport()).at_full_span());
  // The window only grows, about one place.
  auto before = width();
  for (int i = 0; i < 100; ++i) {
    rig.clock.pass(10ms);
    CHECK(width() >= before);
    before = width();
  }
  CHECK(mov::test::must(rig.chart().viewport()).at_full_span());
}

// ---- The card around the chart ----

namespace {

struct CardRig {
  CardRig() {
    shell.state().stationLayers()->install<mov::core::provider::Coops>(
        mov::test::four_coops_layer(
            R"({"id":"8729840","name":"Pensacola","lon":-87.2112,"lat":30.4044,"coops":{"observed":["six_minute"],"predictions":"any_interval"}})"));
    mov::test::open_chart(shell, "8729840");
    draw();
    shell.harness.set_motion(true);
  }

  void draw() const { static_cast<void>(shell.harness.window().grabWindow()); }
  /// Shows or hides the residual, at once, and draws two frames of it.
  void show_residual(bool shown) {
    shell.state().details()->chart()->setVisible(chart::gauge::residual, shown);
    REQUIRE(mov::test::drive_until(
        [&] {
          return shell.state().details()->chart()->panel()->panes()->rowCount(
                     {}) == (shown ? 2 : 1);
        },
        5s));
    draw();
    draw();
  }
  [[nodiscard]] double bottom(const char* name) const {
    const QQuickItem& item = *item_named(shell.harness, name);
    return item.mapToScene(QPointF{0, item.height()}).y();
  }
  [[nodiscard]] double card() const {
    return item_named(shell.harness, "detailsFrame")->height();
  }
  /// Where the card's left edge is drawn.
  [[nodiscard]] double left() const {
    return item_named(shell.harness, "detailsFrame")
        ->mapToScene(QPointF{0, 0})
        .x();
  }
  void pass(std::chrono::milliseconds by) {
    clock.pass(by);
    draw();
  }

  ManualAnimation clock;
  mov::test::ScratchDir dir;
  mov::test::ShellRig shell{dir.path(), mov::test::ShellWindow::usual,
                            mov::test::providers::answer};
};

}  // namespace

TEST_CASE("The card grows by a pane, and what is under the plots goes with it",
          "[ui][chart_motion]") {
  CardRig rig;
  const double low = rig.card();
  const double axis = rig.bottom("timeAxis");
  const double summary = rig.bottom("detailsSummary");
  const double needed = mov::test::layout_number(rig.shell, "detailsHeight");

  rig.show_residual(true);
  // The map's controls are told of the height to come, once.
  CHECK(mov::test::layout_number(rig.shell, "detailsHeight") == needed + 130.0);
  CHECK(rig.card() == low);
  CHECK_THAT(rig.bottom("timeAxis"), WithinAbs(axis, 1.0));

  rig.pass(100ms);
  const double grown = rig.card() - low;
  check_come(grown / 130.0, 100ms);
  CHECK_THAT(rig.bottom("timeAxis") - axis, WithinAbs(grown, 1.0));
  CHECK_THAT(rig.bottom("detailsSummary") - summary, WithinAbs(grown, 1.0));

  // Back from where it is.
  rig.show_residual(false);
  CHECK_THAT(rig.card() - low, WithinAbs(grown, 1.0));
  rig.pass(100ms);
  CHECK(rig.card() < low + grown);
  CHECK(rig.card() > low);
  rig.pass(110ms);
  CHECK(rig.card() == low);
  CHECK(rig.bottom("timeAxis") == axis);
  CHECK(rig.bottom("detailsSummary") == summary);
}

// The two motions of the first card are drawn on different things: its place
// and its height.
TEST_CASE("A card that comes grows on its way in", "[ui][chart_motion]") {
  CardRig rig;
  const double home = rig.left();
  const double whole = rig.card();
  rig.shell.state().selection()->clear();
  rig.pass(500ms);
  REQUIRE_FALSE(item_named(rig.shell.harness, "detailsFrame")->isVisible());

  mov::test::select_a_station(rig.shell, "8729840");
  // A frame of the card while it loads.
  rig.draw();
  const double low = rig.card();
  REQUIRE(low < whole);
  const app::Chart& shown = *rig.shell.state().details()->chart();
  REQUIRE(mov::test::drive_until(
      [&] {
        return rig.shell.state().details()->kind() ==
                   app::Details::Kind::Ready and
               shown.unseenDebuts().isEmpty() and
               mov::test::layout_number(rig.shell, "detailsHeight") == whole;
      },
      30s));
  rig.draw();
  CHECK(rig.left() > home);
  CHECK_THAT(rig.card(), WithinAbs(low, 1.0));

  rig.pass(100ms);
  CHECK(rig.left() > home);
  CHECK(rig.left() < home + 24.0);
  check_come((rig.card() - low) / (whole - low), 100ms);
  rig.pass(100ms);
  // In its place, and still growing.
  CHECK(rig.left() == home);
  CHECK(rig.card() < whole);
  rig.pass(100ms);
  CHECK(rig.card() == whole);
}

// It asks for a closer look, not for the show again.
TEST_CASE("The chart expanded while its lines draw in has them whole",
          "[ui][chart_motion]") {
  CardRig rig;
  rig.shell.state().selection()->clear();
  rig.pass(500ms);
  mov::test::select_a_station(rig.shell, "8729840");
  const app::Chart& shown = *rig.shell.state().details()->chart();
  REQUIRE(mov::test::drive_until(
      [&] {
        return rig.shell.state().details()->kind() ==
                   app::Details::Kind::Ready and
               shown.unseenDebuts().isEmpty();
      },
      30s));
  rig.pass(400ms);
  /// How much of the first line of `view`'s first pane shows.
  const auto share = [&rig](const char* view) {
    const QQuickItem& pane =
        *mov::test::item_in(*item_named(rig.shell.harness, view), "pane0");
    const QList<QQuickItem*> lines = ChartViewRig::all(pane, "seriesReveal");
    REQUIRE_FALSE(lines.isEmpty());
    return lines.front()->width() / mov::test::item_in(pane, "lines")->width();
  };
  REQUIRE(share("detailsChart") < 0.9);

  REQUIRE(QMetaObject::invokeMethod(
      item_named(rig.shell.harness, "expandButton"), "click"));
  REQUIRE(mov::test::drive_until(
      [&] {
        rig.draw();
        return shown.expanded()->drawing().has_value();
      },
      5s));
  rig.draw();
  CHECK(share("expandedChartView") == 1.0);
}

TEST_CASE("Without motion the card has its height at once",
          "[ui][chart_motion]") {
  CardRig rig;
  rig.shell.harness.set_motion(false);
  const double low = rig.card();
  rig.show_residual(true);
  CHECK(rig.card() == low + 130.0);
}
