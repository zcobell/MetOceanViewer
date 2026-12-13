// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// mov/core/unit_system.hpp: the unit each system gives each quantity family,
// the refusals, and the conversion of instants and daily values through
// core::convert.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "test_helpers.hpp"

namespace core = mov::core;
using core::DailySeries;
using core::DailyUnitError;
using core::GenericQuantity;
using core::IncompatibleUnits;
using core::Quantity;
using core::QuantityId;
using core::Sample;
using core::SeriesMeta;
using core::StatisticNotConvertible;
using core::TimeSeries;
using core::Unit;
using core::unit_in;
using core::UnitError;
using core::UnitSystem;
using core::UnknownUnit;
using core::usgs::StatisticId;
using mov::test::at_ms;
using mov::test::near;

namespace {

Unit unit(std::string_view text) {
  if (auto u = core::parse_unit(text)) {
    return *u;
  }
  throw std::invalid_argument{std::string{text}};
}

QuantityId generic(std::string_view token) {
  if (auto q = GenericQuantity::parse({.token = token, .standard_name = ""})) {
    return *q;
  }
  throw std::invalid_argument{std::string{token}};
}

Sample value(double v) { return Sample::of(v).value_or(Sample{}); }

/// The sample's value, NaN when it has none (which no check matches).
double value_at(std::span<const Sample> samples, std::size_t i) {
  return samples[i].value().value_or(std::numeric_limits<double>::quiet_NaN());
}

TimeSeries series(QuantityId q, std::optional<Unit> u,
                  std::vector<Sample> samples) {
  std::vector<core::Time> times;
  times.reserve(samples.size());
  for (std::size_t i = 0; i < samples.size(); ++i) {
    times.push_back(at_ms(static_cast<std::int64_t>(i) * 1000));
  }
  return TimeSeries::make(std::move(times), std::move(samples),
                          SeriesMeta::make({.quantity = std::move(q),
                                            .label = "label",
                                            .unit = std::move(u)}))
      .value();
}

DailySeries daily(Quantity q, std::string_view u, StatisticId statistic,
                  std::vector<Sample> samples) {
  std::vector<std::chrono::local_days> days;
  days.reserve(samples.size());
  const std::chrono::local_days first{std::chrono::year{2026} /
                                      std::chrono::October / 1};
  for (std::size_t i = 0; i < samples.size(); ++i) {
    days.push_back(first + std::chrono::days{static_cast<int>(i)});
  }
  return DailySeries::make(
             SeriesMeta::make(
                 {.quantity = q, .label = "daily", .unit = unit(u)}),
             std::move(days), std::move(samples), statistic)
      .value();
}

struct Row {
  Quantity quantity;
  std::string_view from;
  std::string_view metric;
  std::string_view english;
};

}  // namespace

TEST_CASE("unit_in: each registry quantity family in each system",
          "[core][unit_system]") {
  const Row row = GENERATE(
      Row{Quantity::water_level, "m", "m", "ft"},
      Row{Quantity::water_level, "ft", "m", "ft"},
      Row{Quantity::water_level_prediction, "m", "m", "ft"},
      Row{Quantity::wave_height, "m", "m", "ft"},
      Row{Quantity::visibility, "nmi", "m", "nmi"},
      Row{Quantity::visibility, "km", "m", "nmi"},
      Row{Quantity::wind_speed, "m/s", "m/s", "kt"},
      Row{Quantity::wind_gust, "kt", "m/s", "kt"},
      Row{Quantity::current_u, "ft/s", "m/s", "kt"},
      Row{Quantity::air_pressure, "hPa", "hPa", "mb"},
      Row{Quantity::air_pressure, "mH2O", "hPa", "mb"},
      Row{Quantity::air_temperature, "degC", "degC", "degF"},
      Row{Quantity::water_temperature, "degF", "degC", "degF"},
      Row{Quantity::dew_point, "K", "degC", "degF"},
      Row{Quantity::discharge, "ft3/s", "m3/s", "ft3/s"},
      // No English unit: kept as they are, in both systems.
      Row{Quantity::conductivity, "mS/cm", "mS/cm", "mS/cm"},
      Row{Quantity::salinity, "1", "1", "1"},
      Row{Quantity::relative_humidity, "percent", "percent", "percent"},
      Row{Quantity::wind_direction, "degree", "degree", "degree"},
      Row{Quantity::wave_period_dominant, "s", "s", "s"});
  CAPTURE(core::token(row.quantity), row.from);
  CHECK(unit_in(UnitSystem::metric, row.quantity, unit(row.from)) ==
        unit(row.metric));
  CHECK(unit_in(UnitSystem::english, row.quantity, unit(row.from)) ==
        unit(row.english));
}

TEST_CASE("unit_in metric: every registry quantity keeps its canonical unit",
          "[core][unit_system]") {
  // Metric is what station netCDF stores: the canonical unit, unchanged.
  for (std::size_t i = 0; i <= static_cast<std::size_t>(Quantity::difference);
       ++i) {
    const auto q = static_cast<Quantity>(i);
    const std::optional<Unit> canonical = core::canonical_unit(q);
    if (not canonical) {
      continue;  // `difference` has no fixed unit
    }
    CAPTURE(core::token(q));
    CHECK(unit_in(UnitSystem::metric, q, canonical) == *canonical);
  }
}

TEST_CASE("unit_in: a generic quantity goes by its unit's family",
          "[core][unit_system]") {
  const QuantityId gage = generic("gage_height");
  CHECK(unit_in(UnitSystem::metric, gage, unit("ft")) == unit("m"));
  CHECK(unit_in(UnitSystem::english, gage, unit("m")) == unit("ft"));
  CHECK(unit_in(UnitSystem::english, gage, unit("m3/s")) == unit("ft3/s"));
  // A unit of no family has nothing to become.
  CHECK(unit_in(UnitSystem::english, gage, unit("NTU")) == unit("NTU"));
  CHECK(unit_in(UnitSystem::metric, QuantityId{}, unit("degF")) ==
        unit("degC"));
}

TEST_CASE("unit_in: what cannot be converted is an error",
          "[core][unit_system]") {
  const UnitSystem system = GENERATE(UnitSystem::metric, UnitSystem::english);
  SECTION("no unit") {
    CHECK(unit_in(system, Quantity::water_level, std::nullopt) ==
          std::unexpected{UnitError{UnknownUnit{}}});
    CHECK(unit_in(system, QuantityId{}, std::nullopt) ==
          std::unexpected{UnitError{UnknownUnit{}}});
    CHECK(unit_in(system, Quantity::salinity, std::nullopt) ==
          std::unexpected{UnitError{UnknownUnit{}}});
  }
  SECTION("a registry quantity in a unit of another family") {
    CHECK(unit_in(system, Quantity::water_level, unit("degC")) ==
          std::unexpected{UnitError{
              IncompatibleUnits{.from = unit("degC"), .to = unit("m")}}});
    CHECK(unit_in(system, Quantity::air_pressure, unit("m")) ==
          std::unexpected{UnitError{
              IncompatibleUnits{.from = unit("m"), .to = unit("hPa")}}});
  }
  SECTION("a registry quantity in a unit of no family") {
    CHECK(unit_in(system, Quantity::water_level, unit("ft NGVD")) ==
          std::unexpected{UnitError{
              IncompatibleUnits{.from = unit("ft NGVD"), .to = unit("m")}}});
  }
  SECTION("a registry quantity of no family in a family's unit") {
    CHECK(unit_in(system, Quantity::relative_humidity, unit("m")) ==
          std::unexpected{UnitError{
              IncompatibleUnits{.from = unit("m"), .to = unit("percent")}}});
  }
}

TEST_CASE("convert(TimeSeries, UnitSystem): values, unit and datum",
          "[core][unit_system]") {
  const TimeSeries level = series(Quantity::water_level, unit("m"),
                                  {value(1.0), Sample{core::Missing{}},
                                   Sample{core::Dry{}}, value(-0.5)})
                               .assume_datum(core::VerticalDatum::mllw)
                               .value();
  const auto feet = core::convert(level, UnitSystem::english);
  REQUIRE(feet.has_value());
  CHECK(feet->meta().unit() == unit("ft"));
  CHECK(feet->meta().datum() == level.meta().datum());
  CHECK(feet->meta().label() == "label");
  CHECK(near(value_at(feet->samples(), 0), 1.0 / 0.3048));
  CHECK(feet->samples()[1] == Sample{core::Missing{}});
  CHECK(feet->samples()[2] == Sample{core::Dry{}});
  CHECK(near(value_at(feet->samples(), 3), -0.5 / 0.3048));

  // Already metric: unchanged, bit for bit.
  CHECK(core::convert(level, UnitSystem::metric) == level);
}

TEST_CASE("convert(TimeSeries, UnitSystem): temperatures are affine",
          "[core][unit_system]") {
  const auto f = core::convert(series(Quantity::air_temperature, unit("degC"),
                                      {value(0.0), value(100.0), value(-40.0)}),
                               UnitSystem::english);
  REQUIRE(f.has_value());
  CHECK(f->meta().unit() == unit("degF"));
  CHECK(value_at(f->samples(), 0) == 32.0);
  CHECK(value_at(f->samples(), 1) == 212.0);
  CHECK(value_at(f->samples(), 2) == -40.0);
}

TEST_CASE("convert(TimeSeries, UnitSystem): hPa to mb renames the unit",
          "[core][unit_system]") {
  const TimeSeries hpa =
      series(Quantity::air_pressure, unit("hPa"), {value(1013.25)});
  const auto mb = core::convert(hpa, UnitSystem::english);
  REQUIRE(mb.has_value());
  CHECK(mb->meta().unit() == unit("mb"));
  CHECK(value_at(mb->samples(), 0) == 1013.25);
}

TEST_CASE("convert(TimeSeries, UnitSystem): the refusals",
          "[core][unit_system]") {
  CHECK(core::convert(series(Quantity::water_level, std::nullopt, {value(1)}),
                      UnitSystem::english) ==
        std::unexpected{UnitError{UnknownUnit{}}});
  CHECK(core::convert(series(Quantity::wind_speed, unit("m"), {value(1)}),
                      UnitSystem::metric) ==
        std::unexpected{UnitError{
            IncompatibleUnits{.from = unit("m"), .to = unit("m/s")}}});
}

TEST_CASE("convert(TimeSeries, UnitSystem): a round trip is within rounding",
          "[core][unit_system]") {
  const Row row =
      GENERATE(Row{Quantity::water_level, "m", "m", "ft"},
               Row{Quantity::visibility, "m", "m", "nmi"},
               Row{Quantity::wind_speed, "m/s", "m/s", "kt"},
               Row{Quantity::air_pressure, "hPa", "hPa", "mb"},
               Row{Quantity::water_temperature, "degC", "degC", "degF"},
               Row{Quantity::discharge, "m3/s", "m3/s", "ft3/s"});
  CAPTURE(core::token(row.quantity));
  // A fixed seed: the same values on every run.
  std::mt19937_64 rng{20261213};  // NOLINT(cert-msc51-cpp)
  std::uniform_real_distribution<double> dist{-1000.0, 1000.0};
  std::vector<Sample> samples;
  samples.reserve(200);
  for (int i = 0; i < 200; ++i) {
    samples.push_back(value(dist(rng)));
  }
  const TimeSeries metric = series(row.quantity, unit(row.from), samples);
  const auto back =
      core::convert(metric, UnitSystem::english).and_then([](TimeSeries s) {
        return core::convert(std::move(s), UnitSystem::metric);
      });
  REQUIRE(back.has_value());
  CHECK(back->meta() == metric.meta());
  for (std::size_t i = 0; i < samples.size(); ++i) {
    // Temperatures pass through an offset near zero: an absolute bound.
    CHECK(mov::test::near_abs(value_at(back->samples(), i),
                              value_at(metric.samples(), i), 1e-9));
  }
}

TEST_CASE("convert(DailySeries, UnitSystem): daily values",
          "[core][unit_system]") {
  SECTION("a daily mean of discharge") {
    const auto m3 =
        core::convert(daily(Quantity::discharge, "ft3/s", StatisticId::mean(),
                            {value(1000.0), Sample{core::Missing{}}}),
                      UnitSystem::metric);
    REQUIRE(m3.has_value());
    CHECK(m3->meta().unit() == unit("m3/s"));
    CHECK(m3->statistic() == StatisticId::mean());
    CHECK(m3->size() == 2);
    CHECK(near(value_at(m3->samples(), 0), 28.316846592));
    CHECK(m3->samples()[1] == Sample{core::Missing{}});
  }
  SECTION("a standard deviation converts by its scale") {
    const auto ft =
        core::convert(daily(Quantity::discharge, "m3/s",
                            StatisticId::standard_deviation(), {value(1.0)}),
                      UnitSystem::english);
    REQUIRE(ft.has_value());
    CHECK(near(value_at(ft->samples(), 0), 1.0 / 0.028316846592));
  }
  SECTION("a daily maximum temperature takes the offset") {
    const auto f = core::convert(daily(Quantity::water_temperature, "degC",
                                       StatisticId::maximum(), {value(100.0)}),
                                 UnitSystem::english);
    REQUIRE(f.has_value());
    CHECK(value_at(f->samples(), 0) == 212.0);
  }
  SECTION("a sum or spread of temperatures does not") {
    const StatisticId statistic =
        GENERATE(StatisticId::sum(), StatisticId::standard_deviation(),
                 StatisticId::make("01900").value());
    const auto f = core::convert(
        daily(Quantity::water_temperature, "degC", statistic, {value(1.0)}),
        UnitSystem::english);
    CHECK(f == std::unexpected{DailyUnitError{
                   StatisticNotConvertible{.statistic = statistic,
                                           .from = unit("degC"),
                                           .to = unit("degF")}}});
  }
  SECTION("a statistic core does not know converts only by the identity") {
    // 00010 (a variance) would scale by the square; core does not guess.
    const StatisticId variance = StatisticId::make("00010").value();
    CHECK(core::convert(
              daily(Quantity::discharge, "m3/s", variance, {value(4.0)}),
              UnitSystem::english) ==
          std::unexpected{
              DailyUnitError{StatisticNotConvertible{.statistic = variance,
                                                     .from = unit("m3/s"),
                                                     .to = unit("ft3/s")}}});
    const auto mb = core::convert(
        daily(Quantity::air_pressure, "hPa", variance, {value(4.0)}),
        UnitSystem::english);
    REQUIRE(mb.has_value());
    CHECK(mb->meta().unit() == unit("mb"));
    CHECK(mb->samples()[0] == value(4.0));
  }
  SECTION("in the unit it has: unchanged") {
    const DailySeries d =
        daily(Quantity::discharge, "m3/s", StatisticId::mean(), {value(3.0)});
    CHECK(core::convert(d, UnitSystem::metric) == d);
  }
  SECTION("no unit, or one of another family") {
    const DailySeries none =
        DailySeries::make(SeriesMeta::make({.quantity = Quantity::discharge}),
                          {std::chrono::local_days{}}, {value(1.0)},
                          StatisticId::mean())
            .value();
    CHECK(core::convert(none, UnitSystem::metric) ==
          std::unexpected{DailyUnitError{UnknownUnit{}}});
    CHECK(core::convert(daily(Quantity::discharge, "m", StatisticId::mean(),
                              {value(1.0)}),
                        UnitSystem::english) ==
          std::unexpected{DailyUnitError{
              IncompatibleUnits{.from = unit("m"), .to = unit("m3/s")}}});
  }
}
