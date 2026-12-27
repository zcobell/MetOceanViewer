// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// make_readout (mov/app/chart_readout.hpp; docs/chart-design.md §5.7, K21):
// what the crosshair reads, as a function over values.

#include <QString>
#include <QStringList>
#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "chart_test_support.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_readout.hpp"
#include "mov/core/quantity.hpp"
#include "mov/test/must.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/viewport.hpp"

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using app::ReadoutState;
using Catch::Approx;
using mov::test::must;
using namespace mov::test::chart;

namespace {

/// What the only series of `scene` reads at `at`.
[[nodiscard]] QString text_at(const Scene& scene, core::Time at) {
  return scene.read_at(at).rows.at(0).text;
}

/// Waves every 30 minutes in 10-minute rows for four hours, 1.00 m, 1.100 m
/// and so on; the report at 01:30 is lost.
[[nodiscard]] Scene waves() {
  return Scene{
      content_from({{.step = 10min, .count = 40, .sample = [](std::size_t row) {
                       return row % 3 == 0 and row != 9
                                  ? core::finite_or_missing(
                                        1.0 + (static_cast<double>(row) / 30.0))
                                  : core::Sample{core::Missing{}};
                     }}})};
}

}  // namespace

TEST_CASE("the readout says what is under the crosshair",
          "[app][chart][chart_readout]") {
  // Hourly: a value, Missing, Dry, a value, then nothing for six hours.
  const Scene scene{content_from(
      {{.step = 1h,
        .count = 4,
        .sample = [](std::size_t i) -> core::Sample {
          return i == 1   ? core::Sample{core::Missing{}}
                 : i == 2 ? core::Sample{core::Dry{}}
                          : core::finite_or_missing(0.25 *
                                                    static_cast<double>(i + 1));
        }}},
      range(t0, t0 + 10h))};
  const app::Readout value = scene.read_at(t0 + 10min);
  CHECK(value.rows[0].text == QStringLiteral("0.25 m"));
  CHECK(value.rows[0].state == ReadoutState::value);
  // The dot stands on the sample, not under the crosshair.
  CHECK(must(value.rows[0].dot).x == 0.0);
  CHECK(value.cursor.x == Approx(440.0 / 60.0));
  CHECK(value.cursor.time_text == QStringLiteral("Dec 19, 00:10 CST"));

  // Never the neighbour's value inside an outage.
  const app::Readout outage = scene.read_at(t0 + 85min);
  CHECK(outage.rows[0].text == QStringLiteral("Missing"));
  CHECK(outage.rows[0].state == ReadoutState::missing);
  CHECK_FALSE(outage.rows[0].dot);
  CHECK(outage.cursor.description ==
        QStringLiteral("Dec 19, 01:25 CST: Observed missing"));
  const app::Readout dry = scene.read_at(t0 + 125min);
  CHECK(dry.rows[0].state == ReadoutState::dry);
  CHECK(dry.cursor.description ==
        QStringLiteral("Dec 19, 02:05 CST: Observed dry"));
  // Half a step past the last sample, and more.
  CHECK(text_at(scene, t0 + 3h + 30min) == QStringLiteral("1.00 m"));
  const app::Readout none = scene.read_at(t0 + 3h + 32min);
  CHECK(none.rows[0].state == ReadoutState::no_sample);
  CHECK(none.rows[0].text == QStringLiteral("—"));
  CHECK(none.cursor.description ==
        QStringLiteral("Dec 19, 03:32 CST: Observed no value"));

  const app::Readout away = scene.read(view::NoCursor{});
  CHECK_FALSE(away.cursor.shown);
  CHECK(away.rows[0].state == ReadoutState::none);
  CHECK(away.rows[0].text.isEmpty());
}

TEST_CASE("over an unbroken line the readout is the line's nearest value",
          "[app][chart][chart_readout]") {
  const Scene scene = waves();
  CHECK(text_at(scene, t0 + 30min) == QStringLiteral("1.100 m"));
  // At a Missing row that the line runs across: the value, and when it was.
  const app::Readout across = scene.read_at(t0 + 40min);
  CHECK(across.rows[0].text == QStringLiteral("1.100 m at 00:30"));
  CHECK(across.rows[0].state == ReadoutState::value);
  CHECK(must(across.rows[0].dot).x == Approx(scene.draw().x_of(t0 + 30min)));
  CHECK(across.cursor.description ==
        QStringLiteral("Dec 19, 00:40 CST: Observed 1.100 m at 00:30"));
  CHECK(text_at(scene, t0 + 50min) == QStringLiteral("1.200 m at 01:00"));

  // The lost report breaks the line: from value to value it is missing.
  for (const auto at : {70min, 80min, 90min, 100min, 110min}) {
    CHECK(text_at(scene, t0 + at) == QStringLiteral("Missing"));
  }
  CHECK(text_at(scene, t0 + 60min) == QStringLiteral("1.200 m"));
  CHECK(text_at(scene, t0 + 2h) == QStringLiteral("1.400 m"));
}

TEST_CASE("where rows are absent but the line runs on, it is read too",
          "[app][chart][chart_readout]") {
  // Six-minute levels; the rows at 00:30 and 00:36 were never sent.
  std::vector<app::ChartSeries> series{
      chart_series({.count = 5, .sample = values({1, 1, 1, 1, 1})},
                   station("8729840")),
      chart_series(
          {.begin = t0 + 42min, .count = 5, .sample = values({2, 2, 2, 2, 2})},
          station("8729840"))};
  core::TimeAxis times;
  std::vector<core::Sample> samples;
  for (const app::ChartSeries& s : series) {
    std::ranges::copy(s.series->series().times(), std::back_inserter(times));
    std::ranges::copy(s.series->series().samples(),
                      std::back_inserter(samples));
  }
  auto joined = core::TimeSeries::make(std::move(times), std::move(samples),
                                       series[0].series->series().meta());
  REQUIRE(joined.has_value());
  series.pop_back();
  series[0].series =
      std::make_shared<const view::ShownSeries>(view::ShownSeries::make(
          *std::move(joined), view::SeriesRole::observed, 0));
  const Scene scene{content_of(std::move(series))};
  REQUIRE(scene.draw().series[0].lines.size() == 1);
  CHECK(text_at(scene, t0 + 30min) == QStringLiteral("1.00 m at 00:24"));
  CHECK(text_at(scene, t0 + 36min) == QStringLiteral("2.00 m at 00:42"));
}

TEST_CASE("an outage narrower than a column still reads Missing",
          "[app][chart][chart_readout]") {
  // 60 days at 440 pixels: a column is more than three hours, and the
  // one lost hour is drawn as a stroke.
  const Scene scene{
      content_from({{.step = 1h, .count = 1441, .sample = [](std::size_t i) {
                       return i == 360 ? core::Sample{core::Missing{}}
                                       : core::finite_or_missing(1.0);
                     }}})};
  REQUIRE(scene.draw().series[0].lines.size() == 1);
  CHECK(text_at(scene, t0 + 360h) == QStringLiteral("Missing"));
  CHECK(text_at(scene, t0 + 359h) == QStringLiteral("1.00 m"));
}

TEST_CASE("a gauge that was out reads Missing between its rows too",
          "[app][chart][chart_readout]") {
  const Scene scene{content_from({{.count = 5, .sample = all_missing()}})};
  CHECK(text_at(scene, t0 + 6min) == QStringLiteral("Missing"));
  CHECK(text_at(scene, t0 + 9min) == QStringLiteral("Missing"));
}

TEST_CASE("a lone sample is read within half a column",
          "[app][chart][chart_readout]") {
  Scene scene{content_from({{.count = 1, .sample = values({2.5})}},
                           range(t0 - 22h, t0 + 22h))};
  // 44 hours over 440 pixels: half a column is 3 minutes.
  const auto pointer = [&scene](core::Time at) {
    return scene
        .read(view::PointerAt{.fraction = scene.viewport->fraction_of(at)})
        .rows[0]
        .state;
  };
  CHECK(pointer(t0 + 2min) == ReadoutState::value);
  CHECK(pointer(t0 - 2min) == ReadoutState::value);
  CHECK(pointer(t0 + 4min) == ReadoutState::no_sample);
}

TEST_CASE("after now an observation is not missing, it is yet to come",
          "[app][chart][chart_readout]") {
  // A provider that sends empty rows to the end of the range.
  auto specs = gauge_specs();
  for (auto& spec : specs) {
    spec.step = 1h;
    spec.count = 10;
  }
  specs[gauge::observed].sample = specs[gauge::residual].sample = values(
      {1, 1, 1, missing, missing, missing, missing, missing, missing, missing});
  Scene scene{content_from(specs)};
  scene.visible = {true, true, true};
  scene.now = t0 + 4h + 30min;
  const auto before = readings(scene.read_at(t0 + 4h));
  CHECK(before.at(gauge::observed) == QStringLiteral("Missing"));
  CHECK(before.at(gauge::residual) == QStringLiteral("Missing"));
  const auto after = readings(scene.read_at(t0 + 6h));
  CHECK(after.at(gauge::observed) == QStringLiteral("—"));
  CHECK(after.at(gauge::predicted).endsWith(QStringLiteral(" m")));
  CHECK(after.at(gauge::residual) == QStringLiteral("—"));

  // A value after now is shown: hiding it would hide a wrong clock.
  scene.now = t0 + 30min;
  CHECK(readings(scene.read_at(t0 + 2h)).at(gauge::observed) ==
        QStringLiteral("1.00 m"));
}

TEST_CASE("values of one unit line up, and no other unit follows them",
          "[app][chart][chart_readout]") {
  auto specs = gauge_specs();
  specs.push_back({.role = view::SeriesRole::other,
                   .quantity = core::Quantity::air_temperature,
                   .unit = core::TemperatureUnit::celsius});
  for (auto& spec : specs) {
    spec.count = 3;
  }
  specs[0].sample = values({0.448, 9.0, 1.0});
  specs[1].sample = values({0.330, 9.0, 1.0});
  specs[2].sample = values({0.118, 0.02, 0.05});
  specs[3].sample = values({20.0, 30.0, 25.0});
  Scene scene{content_from(specs)};
  // The levels' own axis is coarser.
  CHECK(readings(scene.read_at(t0)).at(0) == QStringLiteral("0.4 m"));
  scene.visible = {true, true, true, true};
  // With the residual beside them, 0.448 - 0.330 = 0.118 can be checked.
  CHECK(readings(scene.read_at(t0)) ==
        QStringList{QStringLiteral("0.448 m"), QStringLiteral("0.330 m"),
                    QStringLiteral("0.118 m"), QStringLiteral("20.0 °C")});
}

TEST_CASE("a dot stands on the line, higher for a higher value",
          "[app][chart][chart_readout]") {
  Scene scene{content_from(gauge_specs())};
  scene.visible = {true, true, true};
  const auto drawing = scene.draw();
  const auto low = scene.read_at(t0);
  const auto high = scene.read_at(t0 + 12h);
  for (const std::size_t i : {0U, 1U, 2U}) {
    const auto higher = must(high.rows[i].dot);
    CHECK(higher.y < must(low.rows[i].dot).y);
    CHECK(higher.pane == (i == 2 ? 1U : 0U));
  }
  const auto& line = drawing.series[0].lines.front();
  const QPointF first = drawing.place(drawing.panes[0], line.front());
  CHECK(must(low.rows[0].dot).x == first.x());
  CHECK(must(low.rows[0].dot).y == first.y());
}

TEST_CASE("the crosshair is drawn inside the window only",
          "[app][chart][chart_readout]") {
  Scene scene{content_from(gauge_specs())};
  scene.show(range(t0 + 24h, t0 + 48h));
  CHECK(scene.read_at(t0 + 24h).cursor.shown);
  // Panned away from it: the keyboard's crosshair waits outside.
  const auto away = scene.read_at(t0 + 23h);
  CHECK_FALSE(away.cursor.shown);
  CHECK(away.rows[0].text.isEmpty());
  CHECK_FALSE(scene.read_at(t0 + 49h).cursor.shown);
  // Before the plot has a width there is no place for one.
  scene.size.width_px = 0.0;
  CHECK_FALSE(scene.read(view::PointerAt{.fraction = 0.5}).cursor.shown);
}

TEST_CASE("a series not drawn has a row and no reading",
          "[app][chart][chart_readout]") {
  Scene scene{content_from(gauge_specs())};
  scene.visible = {true, false, true};
  scene.max_panes = 1;
  const auto readout = scene.read_at(t0);
  REQUIRE(readout.rows.size() == 3);
  CHECK(readout.rows[0].drawn);
  CHECK_FALSE(readout.rows[1].visible);
  CHECK(readout.rows[2].visible);
  CHECK_FALSE(readout.rows[2].drawn);
  CHECK(readout.rows[2].state == ReadoutState::none);
  // Without a drawing every series still has one.
  const auto undrawn =
      app::make_readout(scene.content, scene.visible, nullptr,
                        view::KeyedAt{.at = t0}, scene.now, english());
  CHECK(undrawn.rows.size() == 3);
  CHECK_FALSE(undrawn.cursor.shown);
}

TEST_CASE("the line at now stands inside the window only",
          "[app][chart][chart_readout]") {
  Scene scene{content_from(gauge_specs(), range(t0, t0 + 96h))};
  scene.now = t0 + 24h;
  CHECK(scene.read(view::NoCursor{}).now.shown);
  CHECK(scene.read(view::NoCursor{}).now.x == Approx(110.0));
  scene.show(range(t0 + 48h, t0 + 72h));
  CHECK_FALSE(scene.read(view::NoCursor{}).now.shown);
}

TEST_CASE("a repeated hour is told apart in the crosshair's time",
          "[app][chart][chart_readout]") {
  // Chicago sets its clocks back at 2026-11-01 07:00 UTC.
  const core::Time fall_back{
      std::chrono::sys_days{std::chrono::year{2026} / 11 / 1} + 7h};
  const auto time_text = [&](core::Time at, const QTimeZone& zone) {
    const Scene scene{
        content_of({chart_series({.begin = fall_back - 24h, .count = 481},
                                 station("8729840"))},
                   std::nullopt, zone)};
    return scene.read_at(at).cursor.time_text;
  };
  CHECK(time_text(fall_back - 30min, chicago()) ==
        QStringLiteral("Nov 1, 01:30 CDT"));
  CHECK(time_text(fall_back + 30min, chicago()) ==
        QStringLiteral("Nov 1, 01:30 CST"));
  CHECK(time_text(fall_back + 30min, QTimeZone::utc()) ==
        QStringLiteral("Nov 1, 07:30 UTC"));
}

TEST_CASE("a compared value names its datum, and its station's letter aloud",
          "[app][chart][chart_readout]") {
  auto gauge = chart_series(gauge_specs()[gauge::observed], station("8729840"));
  gauge.color = must(view::CompareSlot::make(0));
  gauge.label = QStringLiteral("Pensacola");
  auto waves = chart_series({.quantity = core::Quantity::wave_height},
                            station("8729108"));
  waves.color = must(view::CompareSlot::make(2));
  waves.label = QStringLiteral("Panama City");
  const Scene scene{content_of({std::move(gauge), std::move(waves)})};
  const app::Readout readout = scene.read_at(t0);
  CHECK(readout.rows[0].label == QStringLiteral("Pensacola"));
  CHECK(readout.rows[0].color.letter() == QStringLiteral("A"));
  CHECK(readout.rows[0].text == QStringLiteral("0.05 m MLLW"));
  // It has none to name.
  CHECK(readout.rows[1].text == QStringLiteral("0.00 m"));
  CHECK(readout.cursor.description ==
        QStringLiteral("Dec 19, 00:00 CST: A Pensacola 0.05 m MLLW, "
                       "C Panama City 0.00 m"));
}
