// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Which of a compare member's series a measure draws, or why none
// (mov/view/compare.hpp; docs/chart-design.md section 6.3).

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "export_test_support.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/series_origin.hpp"

namespace core = mov::core;
namespace view = mov::view;
using core::VerticalDatum;
using mov::test::must;
using mov::test::exports::discharge;
using mov::test::exports::display_of;
using mov::test::exports::hourly;
using mov::test::exports::observed_at;
using mov::test::exports::predicted_at;
using mov::test::exports::wave_height;
using view::Measure;
using view::SeriesMeasure;
using view::SeriesRole;
using view::SitsOut;

namespace {

core::TimeSeries level(double value) {
  return hourly(observed_at(VerticalDatum::mllw), {value, value});
}
core::TimeSeries tide(double value) {
  return hourly(predicted_at(VerticalDatum::mllw), {value, value});
}
core::TimeSeries waves() { return hourly(wave_height, {1.0, 2.0}); }

struct Case {
  std::string_view name;
  std::vector<core::TimeSeries> series;
  /// Of all of them; nullopt: each its quantity's.
  std::optional<view::InputRole> role = std::nullopt;
  std::expected<std::size_t, SitsOut> observed;
  std::expected<std::size_t, SitsOut> predicted;
  std::expected<std::size_t, SitsOut> residual;
};

std::vector<Case> cases() {
  const auto out = [](const SitsOut& why) { return std::unexpected{why}; };
  const SitsOut unobserved = view::NoObservations{};
  const SitsOut unpredicted = view::NoPredictions{};
  const auto undefined = [&](core::ResidualErrc why) {
    return out(view::ResidualUndefined{.why = why});
  };
  return {
      {.name = "a gauge with its tide",
       .series = {level(1.0), tide(0.5)},
       .observed = 0,
       .predicted = 1,
       .residual = 2},
      {.name = "the tide first",
       .series = {tide(0.5), waves(), level(1.0)},
       .observed = 2,
       .predicted = 0,
       .residual = 3},
      {.name = "a gauge without a tide",
       .series = {level(1.0)},
       .observed = 0,
       .predicted = out(unpredicted),
       .residual = out(unpredicted)},
      {.name = "a gauge-less prediction station",
       .series = {tide(0.5)},
       .observed = 0,
       .predicted = 0,
       .residual = out(unobserved)},
      {.name = "a buoy",
       .series = {waves()},
       .observed = 0,
       .predicted = out(unpredicted),
       .residual = out(unpredicted)},
      {.name = "a tide beside something else",
       .series = {tide(0.5), waves()},
       .observed = 1,
       .predicted = 0,
       .residual = out(unobserved)},
      {.name = "several other series: the first",
       .series = {hourly(discharge, {3.0}), waves()},
       .observed = 0,
       .predicted = out(unpredicted),
       .residual = out(unpredicted)},
      {.name = "a run: its water level, not measured",
       .series = {hourly(discharge, {3.0}), level(1.0)},
       .role = view::InputRole::model,
       .observed = 1,
       .predicted = out(unpredicted),
       .residual = out(unpredicted)},
      {.name = "a run without a water level: its first",
       .series = {waves(), hourly(discharge, {3.0})},
       .role = view::InputRole::model,
       .observed = 0,
       .predicted = out(unpredicted),
       .residual = out(unpredicted)},
      {.name = "a tide on another datum",
       .series = {level(1.0), hourly(predicted_at(VerticalDatum::msl), {0.5})},
       .observed = 0,
       .predicted = 1,
       .residual = undefined(core::ResidualErrc::datums_differ)},
      {.name = "observations that are all missing, or none",
       .series = {hourly(observed_at(VerticalDatum::mllw),
                         {std::nullopt, std::nullopt}),
                  hourly(predicted_at(VerticalDatum::mllw), {})},
       .observed = 0,
       .predicted = 1,
       .residual = 2},
      {.name = "no series at all",
       .series = {},
       .observed = out(unobserved),
       .predicted = out(unpredicted),
       .residual = out(unobserved)},
  };
}

}  // namespace

TEST_CASE("a measure draws one series of a member, or says why none",
          "[view][compare]") {
  for (const Case& c : cases()) {
    CAPTURE(c.name);
    const auto display = display_of(c.series, c.role);
    // The series drawn, by its place in the display.
    const auto drawn = [&display](SeriesMeasure measure) {
      return view::member_series(measure, display)
          .transform([&display](const auto& series) {
            return static_cast<std::size_t>(series.get() -
                                            display->series.data());
          });
    };
    CHECK(drawn(SeriesMeasure::observed) == c.observed);
    CHECK(drawn(SeriesMeasure::predicted) == c.predicted);
    CHECK(drawn(SeriesMeasure::residual) == c.residual);
  }
}

TEST_CASE("a station of a run's current is compared by the speed",
          "[view][compare]") {
  const core::QuantityId current_speed =
      mov::test::must(core::GenericQuantity::parse(
          {.token = "current_speed", .standard_name = "sea_water_speed"}));
  const auto speed = [](const core::QuantityId& q, double value,
                        view::SeriesOrigin origin) {
    return view::SeriesInput{
        .series =
            hourly({.quantity = q, .unit = core::SpeedUnit::meter_per_second},
                   {value}),
        .role = view::InputRole::other,
        .surface = std::nullopt,
        .origin = origin};
  };
  constexpr core::ColumnIndex u{0};
  constexpr core::ColumnIndex v{1};
  const auto display =
      std::make_shared<const view::DisplayedSeries>(view::display_series(
          {speed(core::Quantity::current_u, 3.0, view::FromColumn{u}),
           speed(core::Quantity::current_v, 4.0, view::FromColumn{v}),
           speed(current_speed, 5.0, view::FromComponents{{u, v}})},
          core::UnitSystem::metric));
  const auto drawn = view::member_series(SeriesMeasure::observed, display);
  REQUIRE(drawn.has_value());
  CHECK((*drawn)->series().meta().quantity() == current_speed);
}

TEST_CASE("the measures are offered in order, and one is a difference",
          "[view][compare]") {
  CHECK(std::ranges::equal(
      view::series_measures,
      std::array{SeriesMeasure::observed, SeriesMeasure::predicted,
                 SeriesMeasure::residual}));
  CHECK_FALSE(view::is_difference(SeriesMeasure::observed));
  CHECK_FALSE(view::is_difference(SeriesMeasure::predicted));
  CHECK(view::is_difference(SeriesMeasure::residual));
}

TEST_CASE("a member's series keeps its display alive", "[view][compare]") {
  auto display = display_of({level(1.0)});
  const auto series = view::member_series(SeriesMeasure::observed, display);
  display.reset();
  REQUIRE(series.has_value());
  CHECK((*series)->series().size() == 2);
}

TEST_CASE("a prediction stands in for observations only where they were asked",
          "[view][compare]") {
  const auto display =
      display_of({hourly(observed_at(VerticalDatum::mllw), {1.0, 2.0}),
                  hourly(predicted_at(VerticalDatum::mllw), {1.0, 1.5})});
  REQUIRE(display->series.size() == 3);
  for (const view::ShownSeries& s : display->series) {
    const bool predicted = s.role() == view::SeriesRole::predicted;
    CHECK(view::is_stand_in(SeriesMeasure::observed, s) == predicted);
    CHECK_FALSE(view::is_stand_in(SeriesMeasure::predicted, s));
    CHECK_FALSE(view::is_stand_in(SeriesMeasure::residual, s));
  }
}

// ---- The runs' measures ----

namespace {

constexpr view::LayerId storm{4};
constexpr view::LayerId calm{7};
const core::QuantityId water_level{core::Quantity::water_level};

core::TimeSeries modeled(const mov::test::exports::Values& values,
                         VerticalDatum datum = VerticalDatum::mllw) {
  mov::test::exports::Kind kind = observed_at(datum);
  kind.label = "Run";
  return hourly(kind, values);
}

using mov::test::exports::Values;
Values values_of(const view::ShownSeries& series) {
  return core::to_vector(series.series().samples() |
                         std::views::transform(&core::Sample::value));
}

}  // namespace

TEST_CASE("each run brings two measures, after the members' own",
          "[view][compare][runs]") {
  CHECK(view::measures({}) == std::vector<Measure>{SeriesMeasure::observed,
                                                   SeriesMeasure::predicted,
                                                   SeriesMeasure::residual});
  CHECK(view::measures(std::array{storm, calm}) ==
        std::vector<Measure>{SeriesMeasure::observed, SeriesMeasure::predicted,
                             SeriesMeasure::residual, view::ModelMeasure{storm},
                             view::ModelMinusObserved{storm},
                             view::ModelMeasure{calm},
                             view::ModelMinusObserved{calm}});

  CHECK(view::run_of(SeriesMeasure::observed) == std::nullopt);
  CHECK(view::run_of(view::ModelMeasure{storm}) == storm);
  CHECK(view::run_of(view::ModelMinusObserved{calm}) == calm);
  CHECK_FALSE(view::is_difference(Measure{view::ModelMeasure{storm}}));
  CHECK(view::is_difference(Measure{view::ModelMinusObserved{storm}}));
}

TEST_CASE("a member is compared with a run by its observed line",
          "[view][compare][runs]") {
  CHECK(view::compared_quantity(display_of({level(1.0), tide(0.5)})) ==
        water_level);
  // A gauge that only predicts has a water level all the same.
  CHECK(view::compared_quantity(display_of({tide(0.5)})) == water_level);
  CHECK(view::compared_quantity(display_of({waves()})) ==
        core::QuantityId{core::Quantity::wave_height});
  CHECK(view::compared_quantity(display_of({})) ==
        std::unexpected{SitsOut{view::NoObservations{}}});
  CHECK(view::compared_quantity(display_of({hourly(
            {.quantity = core::Quantity::wind_direction, .unit = std::nullopt},
            {10.0, 20.0})})) ==
        std::unexpected{SitsOut{view::OnlyDirection{}}});
}

TEST_CASE("a run gives its line, and that less the observations",
          "[view][compare][runs]") {
  const auto member = display_of({level(1.0), tide(0.5)});
  auto run =
      display_of({waves(), modeled({1.5, 0.75})}, view::InputRole::model);
  const view::RunAnswer answer =
      view::run_lines(member, run, water_level, water_level);
  REQUIRE(answer.has_value());
  CHECK(answer->run == run);
  CHECK(answer->model.get() == &run->series.back());
  REQUIRE(answer->minus_observed.has_value());
  const view::ShownSeries& difference = **answer->minus_observed;
  CHECK(difference.role() == SeriesRole::model_minus_observed);
  CHECK(values_of(difference) == Values{0.5, -0.25});
  CHECK(series_label(difference) == "Model \u2212 observed");
  // The one of largest magnitude, as a residual has it.
  CHECK(must(view::peak_of(difference, std::nullopt)).value == 0.5);

  CHECK(must(view::run_series(view::ModelMeasure{storm}, *answer)).get() ==
        answer->model.get());
  CHECK(
      must(view::run_series(view::ModelMinusObserved{storm}, *answer)).get() ==
      &difference);
  // Its line keeps the run's display alive.
  const auto line = answer->model;
  run.reset();
  CHECK(line->series().size() == 2);

  SECTION("against the tide it is the tide that is taken from it") {
    const view::RunAnswer tidal = view::run_lines(
        member, display_of({modeled({1.5, 0.75})}, view::InputRole::model),
        view::PredictedTide{}, water_level);
    REQUIRE(tidal.has_value());
    REQUIRE(tidal->minus_observed.has_value());
    CHECK(values_of(**tidal->minus_observed) == Values{1.0, 0.25});
  }
  SECTION("what was done to the second series is told of the right one") {
    const auto changed = [](core::TimeSeries series, view::InputRole role) {
      return std::make_shared<const view::DisplayedSeries>(
          view::display_series({{.series = std::move(series),
                                 .role = role,
                                 .surface = std::nullopt,
                                 .note = {.moved = "+0.1 m", .stated = {}}}},
                               core::UnitSystem::metric));
    };
    const auto note_of = [&](core::TimeSeries series, view::InputRole role,
                             const view::ComparedWith& against) {
      const view::RunAnswer moved = view::run_lines(
          changed(std::move(series), role),
          display_of({modeled({1.5, 0.75})}, view::InputRole::model), against,
          water_level);
      REQUIRE(moved.has_value());
      REQUIRE(moved->minus_observed.has_value());
      return (*moved->minus_observed)->note().moved;
    };
    CHECK(note_of(level(1.0), view::InputRole::observed, water_level) ==
          "observed +0.1 m");
    CHECK(note_of(tide(1.0), view::InputRole::predicted,
                  view::PredictedTide{}) == "predicted +0.1 m");
  }
  SECTION("a run less itself is nothing") {
    const view::RunAnswer same = view::run_lines(
        display_of({modeled({1.0, 0.75})}),
        display_of({modeled({1.0, 0.75})}, view::InputRole::model), water_level,
        water_level);
    REQUIRE(same.has_value());
    REQUIRE(same->minus_observed.has_value());
    CHECK(values_of(**same->minus_observed) == Values{0.0, 0.0});
  }
}

TEST_CASE("a run that cannot be subtracted from has its line, and says why",
          "[view][compare][runs]") {
  const auto minus = [](const auto& member, core::TimeSeries series,
                        const view::ComparedWith& against = water_level) {
    const view::RunAnswer answer = view::run_lines(
        member, display_of({std::move(series)}, view::InputRole::model),
        against, water_level);
    REQUIRE(answer.has_value());
    CHECK(answer->model != nullptr);
    return view::run_series(view::ModelMinusObserved{storm}, *answer);
  };
  const auto out = [](const SitsOut& why) { return std::unexpected{why}; };
  CHECK(minus(display_of({level(1.0)}),
              modeled({1.0, 2.0}, VerticalDatum::msl)) ==
        out(view::NotSubtracted{.why = core::ComparisonErrc::datums_differ,
                                .against = water_level,
                                .gauge_datum = VerticalDatum::mllw,
                                .run_datum = VerticalDatum::msl}));
  CHECK(minus(display_of({level(1.0)}), modeled({1.0})) ==
        out(view::NotSubtracted{.why = core::TooFewTimes{.matched = 1},
                                .against = water_level,
                                .gauge_datum = VerticalDatum::mllw,
                                .run_datum = VerticalDatum::mllw}));
  // Of the tide, whose datum can be another than that of the level.
  CHECK(minus(display_of({level(1.0), tide(1.0)}),
              modeled({1.0, 2.0}, VerticalDatum::msl), view::PredictedTide{}) ==
        out(view::NotSubtracted{.why = core::ComparisonErrc::datums_differ,
                                .against = view::PredictedTide{},
                                .gauge_datum = VerticalDatum::mllw,
                                .run_datum = VerticalDatum::msl}));
  CHECK(minus(display_of({tide(1.0)}), modeled({1.0, 2.0})) ==
        out(view::NoObservations{}));
  CHECK(minus(display_of({level(1.0)}), modeled({1.0, 2.0}),
              view::PredictedTide{}) == out(view::NoPredictions{}));
}

TEST_CASE("a run without the quantity has no station here",
          "[view][compare][runs]") {
  const view::RunAnswer answer = view::run_lines(
      display_of({level(1.0)}), display_of({waves()}, view::InputRole::model),
      water_level, water_level);
  REQUIRE_FALSE(answer.has_value());
  CHECK(answer.error() == SitsOut{view::NoStationOfRun{}});
}

TEST_CASE("a station of the run itself has its own line, and no difference",
          "[view][compare][runs]") {
  const auto member =
      display_of({waves(), modeled({1.0, 2.0})}, view::InputRole::model);
  const view::RunAnswer answer = view::own_run_lines(member);
  REQUIRE(answer.has_value());
  CHECK(must(view::run_series(view::ModelMeasure{storm}, *answer)).get() ==
        &member->series.back());
  CHECK(view::run_series(view::ModelMinusObserved{storm}, *answer) ==
        std::unexpected{SitsOut{view::NoObservations{}}});
}
