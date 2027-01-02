// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The rows of the comparison of runs with a gauge (mov/view/comparison.hpp).
// The measures and the peaks themselves are core's, and tested there.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <expected>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/time_span.hpp"

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;
using core::ComparisonErrc;
using core::Quantity;
using core::VerticalDatum;
using mov::test::must;
using view::InputRole;
using view::NotCompared;
using view::SeriesRole;

namespace {

const core::Time t0{std::chrono::sys_days{std::chrono::year{2004} / 9 / 16}};

using Values = std::vector<std::optional<double>>;

struct Kind {
  core::QuantityId quantity = Quantity::water_level;
  std::optional<core::Unit> unit = core::LengthUnit::meter;
  std::optional<VerticalDatum> datum = VerticalDatum::navd88;
};

/// Hourly `values` from `start` on; nullopt is Missing.
core::TimeSeries hourly(const Values& values, Kind kind = {},
                        core::Time start = t0) {
  auto axis = core::to_vector(std::views::iota(std::size_t{0}, values.size()) |
                              std::views::transform([start](std::size_t i) {
                                return start + std::chrono::hours{i};
                              }));
  auto samples = core::to_vector(
      values | std::views::transform([](std::optional<double> v) {
        return v ? core::finite_or_missing(*v) : core::Sample{core::Missing{}};
      }));
  core::TimeSeries made = must(core::TimeSeries::make(
      std::move(axis), std::move(samples),
      core::SeriesMeta::make({.quantity = std::move(kind.quantity),
                              .unit = std::move(kind.unit)})));
  return kind.datum ? must(std::move(made).assume_datum(*kind.datum))
                    : std::move(made);
}

core::TimeRange hours(int first, int end) {
  return must(core::TimeRange::make(t0 + std::chrono::hours{first},
                                    t0 + std::chrono::hours{end}));
}
const core::TimeRange whole_day = hours(0, 24);

view::SeriesInput input(core::TimeSeries series, InputRole role) {
  return {.series = std::move(series), .role = role, .surface = std::nullopt};
}

std::vector<core::Time> times_of(const view::Comparison& row) {
  REQUIRE(row.has_value());
  return core::to_vector(row->matched.values() |
                         std::views::transform(&core::MatchedValue::time));
}

}  // namespace

TEST_CASE("The gauge's side is what it measured, or its tide",
          "[view][comparison]") {
  std::vector<view::SeriesInput> inputs;
  inputs.push_back(
      input(hourly({0.1, 0.2}, {.quantity = Quantity::water_level_prediction}),
            InputRole::predicted));
  inputs.push_back(input(hourly({1.0, 2.0}), InputRole::observed));
  const view::DisplayedSeries gauge =
      view::display_series(std::move(inputs), core::UnitSystem::metric);

  const view::ShownSeries* const measured =
      view::observed_series(gauge, core::QuantityId{Quantity::water_level});
  REQUIRE(measured != nullptr);
  CHECK(measured->role() == SeriesRole::observed);
  const view::ShownSeries* const tide =
      view::observed_series(gauge, view::PredictedTide{});
  REQUIRE(tide != nullptr);
  CHECK(tide->role() == SeriesRole::predicted);
  CHECK(view::observed_series(gauge, core::QuantityId{Quantity::wind_speed}) ==
        nullptr);

  SECTION("A gauge with its tide alone measured nothing") {
    std::vector<view::SeriesInput> only;
    only.push_back(input(
        hourly({0.1, 0.2}, {.quantity = Quantity::water_level_prediction}),
        InputRole::predicted));
    const view::DisplayedSeries predicts =
        view::display_series(std::move(only), core::UnitSystem::metric);
    CHECK(view::observed_series(
              predicts, core::QuantityId{Quantity::water_level}) == nullptr);
  }
  SECTION("A wind of a network has no role of its own") {
    std::vector<view::SeriesInput> wind;
    wind.push_back(
        input(hourly({5.0, 6.0}, {.quantity = Quantity::wind_speed,
                                  .unit = core::SpeedUnit::meter_per_second,
                                  .datum = std::nullopt}),
              InputRole::other));
    const view::DisplayedSeries shown =
        view::display_series(std::move(wind), core::UnitSystem::metric);
    CHECK(
        view::observed_series(shown, core::QuantityId{Quantity::wind_speed}) ==
        &shown.series.front());
  }
}

TEST_CASE("The run's side is its series of the quantity",
          "[view][comparison]") {
  std::vector<view::SeriesInput> inputs;
  inputs.push_back(
      input(hourly({900.0}, {.quantity = Quantity::air_pressure,
                             .unit = core::PressureUnit::hectopascal,
                             .datum = std::nullopt}),
            InputRole::model));
  inputs.push_back(input(hourly({1.0}), InputRole::model));
  const view::DisplayedSeries run =
      view::display_series(std::move(inputs), core::UnitSystem::metric);
  CHECK(view::modeled_series(run, core::QuantityId{Quantity::water_level}) ==
        &run.series.back());
  CHECK(view::modeled_series(run, core::QuantityId{Quantity::wind_speed}) ==
        nullptr);
}

TEST_CASE("A run beside its gauge has its measures and its peak",
          "[view][comparison]") {
  const auto row = view::compare(hourly({0.0, 1.0, 3.0, 1.0, 0.0}),
                                 hourly({0.5, 1.5, 3.5, 1.5, 0.5}), whole_day);
  REQUIRE(row.has_value());
  CHECK(row->matched.values().size() == 5);
  CHECK(row->skill.bias == 0.5);
  CHECK(row->skill.rmse == 0.5);
  const auto* const peak = std::get_if<core::PeakDifference>(&row->peak);
  REQUIRE(peak != nullptr);
  CHECK(peak->height() == 0.5);
  CHECK(peak->delay() == 0ms);
  CHECK(view::time_compared(*row) ==
        view::TimeSpan{.first = t0, .last = t0 + 4h});
}

TEST_CASE("Only the time asked for is compared", "[view][comparison]") {
  const auto row =
      view::compare(hourly({0.0, 1.0, 3.0, 1.0, 0.0}),
                    hourly({9.0, 1.5, 3.5, 1.5, 9.0}), hours(1, 4));
  REQUIRE(row.has_value());
  CHECK(row->skill.bias == 0.5);
  CHECK(view::time_compared(*row) ==
        view::TimeSpan{.first = t0 + 1h, .last = t0 + 3h});
}

TEST_CASE("Why a run has no measures", "[view][comparison]") {
  const core::TimeSeries gauge = hourly({0.0, 1.0, 3.0, 1.0, 0.0});
  const auto why = [&gauge](const core::TimeSeries& run) {
    const view::Comparison row = view::compare(gauge, run, whole_day);
    REQUIRE_FALSE(row.has_value());
    return row.error();
  };
  SECTION("Its datum") {
    CHECK(why(hourly({1.0, 2.0}, {.datum = std::nullopt})) ==
          NotCompared{ComparisonErrc::modeled_datum_unknown});
    CHECK(why(hourly({1.0, 2.0}, {.datum = VerticalDatum::mllw})) ==
          NotCompared{ComparisonErrc::datums_differ});
  }
  SECTION("It is at another time") {
    CHECK(why(hourly({1.0, 2.0, 3.0}, {}, t0 + 48h)) ==
          NotCompared{view::RunAtOtherTime{
              .covers = {.first = t0 + 48h, .last = t0 + 50h}}});
  }
  SECTION("It has no sample at all") {
    CHECK(why(hourly({})) ==
          NotCompared{view::NoSeries{.of = view::NoSeries::Of::run}});
  }
  SECTION("Its values are too far apart") {
    // The second one is after the gauge's last: one time alone is matched.
    const core::TimeSeries sparse = must(core::TimeSeries::make(
        {t0 + 1h, t0 + 5h},
        {core::finite_or_missing(1.0), core::finite_or_missing(1.0)},
        core::SeriesMeta::make({.quantity = Quantity::water_level,
                                .unit = core::LengthUnit::meter})));
    CHECK(why(must(
              core::TimeSeries{sparse}.assume_datum(VerticalDatum::navd88))) ==
          NotCompared{core::StepTooLong{.step = 4h}});
  }
  SECTION("Nothing is filled in across what is missing") {
    CHECK(why(hourly({std::nullopt, 1.0, std::nullopt, std::nullopt,
                      std::nullopt, 1.0})) ==
          NotCompared{core::TooFewTimes{.matched = 1}});
  }
  SECTION("One time in common is too few") {
    CHECK(why(hourly({1.0})) == NotCompared{core::TooFewTimes{.matched = 1}});
  }
}

TEST_CASE("Two shown stations are compared by what each has",
          "[view][comparison]") {
  const auto shown = [](core::TimeSeries series, InputRole role) {
    std::vector<view::SeriesInput> inputs;
    inputs.push_back(input(std::move(series), role));
    return view::display_series(std::move(inputs), core::UnitSystem::metric);
  };
  const core::TimeSeries level = hourly({0.0, 1.0, 3.0, 1.0, 0.0});
  const core::TimeSeries modeled = hourly({0.5, 1.5, 3.5, 1.5, 0.5});
  const view::DisplayedSeries gauge = shown(level, InputRole::observed);
  const view::DisplayedSeries run = shown(modeled, InputRole::model);
  const auto compared = [&](const view::ComparedWith& against,
                            const core::QuantityId& quantity) {
    return view::compare_shown(
        {.gauge = gauge, .against = against, .run = run, .quantity = quantity},
        whole_day);
  };
  const core::QuantityId water_level{Quantity::water_level};
  const core::QuantityId wind{Quantity::wind_speed};
  CHECK(compared(water_level, water_level) ==
        view::compare(level, modeled, whole_day));
  // The gauge has no prediction here.
  CHECK(compared(view::PredictedTide{}, water_level) ==
        std::unexpected{
            NotCompared{view::NoSeries{.of = view::NoSeries::Of::gauge}}});
  CHECK(compared(water_level, wind) ==
        std::unexpected{
            NotCompared{view::NoSeries{.of = view::NoSeries::Of::run}}});
}

TEST_CASE("A run beside the predicted tide has its measures",
          "[view][comparison]") {
  std::vector<view::SeriesInput> inputs;
  inputs.push_back(input(hourly({9.0, 9.0, 9.0}), InputRole::observed));
  inputs.push_back(input(
      hourly({0.0, 0.5, 0.0}, {.quantity = Quantity::water_level_prediction}),
      InputRole::predicted));
  const view::DisplayedSeries gauge =
      view::display_series(std::move(inputs), core::UnitSystem::metric);
  std::vector<view::SeriesInput> modeled;
  modeled.push_back(input(hourly({0.25, 0.75, 0.25}), InputRole::model));
  const view::DisplayedSeries run =
      view::display_series(std::move(modeled), core::UnitSystem::metric);

  const view::Comparison row =
      view::compare_shown({.gauge = gauge,
                           .against = view::PredictedTide{},
                           .run = run,
                           .quantity = Quantity::water_level},
                          whole_day);
  REQUIRE(row.has_value());
  CHECK(row->skill.bias == 0.25);
  CHECK(row->matched.values().size() == 3);
}

TEST_CASE("A gauge that is dry about its peak did not observe it",
          "[view][comparison]") {
  std::vector<core::Sample> samples{core::finite_or_missing(0.0),
                                    core::finite_or_missing(1.0),
                                    core::Dry{},
                                    core::Dry{},
                                    core::finite_or_missing(1.0),
                                    core::finite_or_missing(0.0)};
  const core::TimeSeries gauge =
      must(must(core::TimeSeries::make(
                    {t0, t0 + 1h, t0 + 2h, t0 + 3h, t0 + 4h, t0 + 5h},
                    std::move(samples),
                    core::SeriesMeta::make({.quantity = Quantity::water_level,
                                            .unit = core::LengthUnit::meter})))
               .assume_datum(VerticalDatum::navd88));
  const view::Comparison row =
      view::compare(gauge, hourly({0.0, 1.0, 3.0, 2.0, 1.0, 0.0}), whole_day);
  REQUIRE(row.has_value());
  // Dry is no value: it is not matched, and hides the peak.
  CHECK(row->matched.values().size() == 4);
  CHECK(row->skill.bias == 0.0);
  const auto* const withheld = std::get_if<core::PeakWithheld>(&row->peak);
  REQUIRE(withheld != nullptr);
  CHECK(std::holds_alternative<core::NotObserved>(*withheld));
}

TEST_CASE("Runs at the same times", "[view][comparison]") {
  const core::TimeSeries gauge = hourly({0.0, 1.0, 3.0, 1.0, 0.0});
  const view::Comparison all =
      view::compare(gauge, hourly({0.0, 1.0, 3.0, 1.0, 5.0}), whole_day);
  const view::Comparison late =
      view::compare(gauge, hourly({2.0, 4.0, 2.0}, {}, t0 + 1h), whole_day);
  const view::Comparison without = view::compare(
      gauge, hourly({1.0, 1.0}, {.datum = std::nullopt}), whole_day);

  CHECK(view::at_same_times({}).empty());

  const std::vector<view::Comparison> same =
      view::at_same_times(std::array{all, late, without});
  REQUIRE(same.size() == 3);
  const std::vector<core::Time> common{t0 + 1h, t0 + 2h, t0 + 3h};
  CHECK(times_of(same[0]) == common);
  CHECK(times_of(same[1]) == common);
  CHECK(same[0]->skill.bias == 0.0);
  CHECK(same[1]->skill.bias == 1.0);
  CHECK(same[0]->peak == all->peak);
  // It does not keep the others from having times in common.
  CHECK(same[2] == without);

  SECTION("Runs without two common times") {
    const view::Comparison early =
        view::compare(gauge, hourly({0.0, 1.0}), whole_day);
    const std::vector<view::Comparison> apart =
        view::at_same_times(std::array{early, late});
    const auto one = [](const view::Comparison& row) {
      return not row.has_value() and
             row.error() == NotCompared{core::TooFewTimes{.matched = 1}};
    };
    CHECK(apart.size() == 2);
    CHECK(std::ranges::all_of(apart, one));
  }
}
