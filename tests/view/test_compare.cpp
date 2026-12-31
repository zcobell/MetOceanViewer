// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Which of a compare member's series a measure draws, or why none
// (mov/view/compare.hpp; docs/chart-design.md section 6.3).

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <expected>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

#include "export_test_support.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/series_origin.hpp"

namespace core = mov::core;
namespace view = mov::view;
using core::VerticalDatum;
using mov::test::exports::discharge;
using mov::test::exports::display_of;
using mov::test::exports::hourly;
using mov::test::exports::observed_at;
using mov::test::exports::predicted_at;
using mov::test::exports::wave_height;
using view::Measure;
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
  const auto out = [](SitsOut why) { return std::unexpected{why}; };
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
    const auto drawn = [&display](Measure measure) {
      return view::member_series(measure, display)
          .transform([&display](const auto& series) {
            return static_cast<std::size_t>(series.get() -
                                            display->series.data());
          });
    };
    CHECK(drawn(Measure::observed) == c.observed);
    CHECK(drawn(Measure::predicted) == c.predicted);
    CHECK(drawn(Measure::residual) == c.residual);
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
  const auto drawn = view::member_series(Measure::observed, display);
  REQUIRE(drawn.has_value());
  CHECK((*drawn)->series().meta().quantity() == current_speed);
}

TEST_CASE("the measures are offered in order, and one is a difference",
          "[view][compare]") {
  CHECK(std::ranges::equal(
      view::measures,
      std::array{Measure::observed, Measure::predicted, Measure::residual}));
  CHECK_FALSE(view::is_difference(Measure::observed));
  CHECK_FALSE(view::is_difference(Measure::predicted));
  CHECK(view::is_difference(Measure::residual));
}

TEST_CASE("a member's series keeps its display alive", "[view][compare]") {
  auto display = display_of({level(1.0)});
  const auto series = view::member_series(Measure::observed, display);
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
    CHECK(view::is_stand_in(Measure::observed, s) == predicted);
    CHECK_FALSE(view::is_stand_in(Measure::predicted, s));
    CHECK_FALSE(view::is_stand_in(Measure::residual, s));
  }
}
