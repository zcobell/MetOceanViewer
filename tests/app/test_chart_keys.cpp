// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The arrow keys' rules (mov/app/chart_keys.hpp; docs/chart-design.md §5.7):
// which series they follow and where a step lands, as functions over values.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "chart_test_support.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_keys.hpp"
#include "mov/app/chart_panes.hpp"
#include "mov/test/must.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/viewport.hpp"

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using mov::test::must;
using namespace mov::test::chart;

namespace {

[[nodiscard]] std::optional<core::Time> step(const Scene& scene,
                                             const view::Cursor& from,
                                             const app::KeyStep& by) {
  return app::stepped(scene.panes(), must(scene.viewport), from, by);
}

[[nodiscard]] std::optional<core::Time> step_from(const Scene& scene,
                                                  core::Time from, int by) {
  return step(scene, view::KeyedAt{.at = from}, app::SampleSteps{by});
}

/// As CO-OPS sends a range past now: observations every 6 minutes until
/// t0 + 24 h, the prediction to t0 + 96 h.
[[nodiscard]] Scene past_now() {
  auto specs = gauge_specs();
  specs[gauge::observed].count = 241;
  specs[gauge::residual].count = 241;
  specs[gauge::predicted].count = 961;
  Scene scene{content_from(specs, range(t0, t0 + 96h))};
  scene.now = t0 + 24h;
  return scene;
}

}  // namespace

TEST_CASE("the keys follow the first drawn series with a value in the window",
          "[app][chart][chart_keys]") {
  // Observations every 6 minutes for a day, a prediction every 10 minutes for
  // four: a step from half an hour tells which one it follows.
  auto specs = gauge_specs();
  specs.resize(2);
  specs[gauge::observed].count = 241;
  specs[gauge::predicted].step = 10min;
  specs[gauge::predicted].count = 577;
  Scene scene{content_from(specs, range(t0, t0 + 96h))};
  const auto next = [&scene] { return step_from(scene, t0 + 30min, 1); };
  constexpr auto observed = t0 + 36min;
  constexpr auto predicted = t0 + 40min;
  CHECK(next() == observed);
  scene.visible = {false, true};
  CHECK(next() == predicted);
  // Nothing observed in the window: the prediction.
  scene.visible = {true, true};
  scene.show(range(t0 + 48h, t0 + 72h));
  CHECK(next() == predicted);
  // No value at all: the first drawn one.
  scene.visible = {true, false};
  CHECK(next() == observed);
  scene.visible = {false, false};
  CHECK_FALSE(next());
  CHECK_FALSE(step(scene, view::NoCursor{}, app::SampleSteps{1}));
}

TEST_CASE("the keys never follow a series in a pane left out",
          "[app][chart][chart_keys]") {
  using core::Quantity;
  const auto other = [](Quantity q, core::Unit unit, SampleAt sample) {
    return SeriesSpec{.role = view::SeriesRole::other,
                      .quantity = q,
                      .step = q == Quantity::wind_direction ? 10min : 6min,
                      .count = 5,
                      .sample = std::move(sample),
                      .unit = std::move(unit)};
  };
  Scene scene{content_from(
      {other(Quantity::water_level, core::LengthUnit::meter, all_missing()),
       other(Quantity::air_temperature, core::TemperatureUnit::celsius,
             all_missing()),
       other(Quantity::air_pressure, core::PressureUnit::millibar,
             all_missing()),
       other(Quantity::wind_direction, core::degree(),
             values({1, 2, 3, 4, 5}))})};
  // The direction's samples are 10 minutes apart, the others' 6.
  CHECK(step_from(scene, t0 + 10min, 1) == t0 + 20min);
  scene.max_panes = 3;
  CHECK(step_from(scene, t0 + 12min, 1) == t0 + 18min);
}

TEST_CASE("the first press shows the crosshair in the middle",
          "[app][chart][chart_keys]") {
  const Scene scene{content_from({{.step = 1h, .count = 11}})};
  CHECK(step(scene, view::NoCursor{}, app::SampleSteps{1}) == t0 + 5h);
  CHECK(step(scene, view::NoCursor{}, app::SampleSteps{-1}) == t0 + 5h);
  // From the pointer the keys go on from where it is.
  CHECK(step(scene, view::PointerAt{.fraction = 0.72}, app::SampleSteps{1}) ==
        t0 + 8h);
}

TEST_CASE("past now the keys go on into the prediction, and back",
          "[app][chart][chart_keys]") {
  const Scene scene = past_now();
  CHECK(step_from(scene, t0 + 24h, 1) == t0 + 24h + 6min);
  CHECK(step_from(scene, t0 + 24h + 6min, 1) == t0 + 24h + 12min);
  CHECK(step_from(scene, t0 + 24h + 6min, -1) == t0 + 24h);
  CHECK(step_from(scene, t0 + 96h, 1) == t0 + 96h);
  CHECK(step(scene, view::KeyedAt{.at = t0 + 23h},
             app::TickSteps{.count = 1, .step = view::ClockStep{12h}}) ==
        t0 + 35h);

  // Predictions alone, as when the whole range is after now.
  Scene future{content_from({gauge_specs()[gauge::predicted]})};
  future.now = t0 - 24h;
  CHECK(step_from(future, t0, 1) == t0 + 6min);
}

TEST_CASE("the keys stop at an outage's rows, not at the rows a line crosses",
          "[app][chart][chart_keys]") {
  // Waves every 30 minutes in 10-minute rows; the report at 90 is lost.
  const Scene scene{content_from(
      {{.step = 10min, .count = 40, .sample = [](std::size_t row) {
          return row % 3 == 0 and row != 9 ? core::finite_or_missing(1.0)
                                           : core::Sample{core::Missing{}};
        }}})};
  CHECK(step_from(scene, t0, 1) == t0 + 30min);
  CHECK(step_from(scene, t0 + 60min, 1) == t0 + 70min);
  CHECK(step_from(scene, t0 + 2h, -1) == t0 + 110min);
}

TEST_CASE("a tick step goes by days and months where the axis does",
          "[app][chart][chart_keys]") {
  const auto axis_step = [](const Scene& scene) { return *scene.draw().step; };
  const auto by_tick = [&](const Scene& scene, core::Time from) {
    return step(scene, view::KeyedAt{.at = from},
                app::TickSteps{.count = 1, .step = axis_step(scene)});
  };
  const Scene days{content_from({{.step = 24h, .count = 13}})};
  REQUIRE(axis_step(days) == view::TimeStep{view::DayStep{2}});
  CHECK(by_tick(days, t0 + 24h) == t0 + 72h);

  const Scene months{content_from({{.step = 24h, .count = 401}})};
  REQUIRE(axis_step(months) == view::TimeStep{view::MonthStep{3}});
  // Three months of a twelfth of a year each, 91.3 days.
  CHECK(by_tick(months, t0) == t0 + (91 * 24h));
}

TEST_CASE("a crosshair is anchored again where the keys now go",
          "[app][chart][chart_keys]") {
  Scene scene = past_now();
  const auto anchored = [&scene](core::Time at) {
    return app::anchored(scene.panes(), *scene.viewport, at);
  };
  // After now it stays in the prediction, though the observations lead.
  CHECK(anchored(t0 + 48h) == t0 + 48h);
  scene.visible = {true, false, false};
  CHECK(anchored(t0 + 48h) == t0 + 24h);
  scene.visible = {false, false, false};
  CHECK_FALSE(anchored(t0 + 48h));
}
