// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// `fetch --units metric|english` (decision 42): the stations' series
// converted before they are assembled, the unit every output format names,
// round trips, the refusals and their messages (docs/cli.md section 3).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "mov/cli/describe.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/series_output.hpp"
#include "mov/core/daily_series.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/error.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/test/scratch_dir.hpp"

namespace {

namespace cli = mov::cli;
namespace core = mov::core;
namespace io = mov::io;
using core::Quantity;
using core::UnitSystem;

core::Unit unit(std::string_view text) {
  if (auto u = core::parse_unit(text)) {
    return *u;
  }
  throw std::invalid_argument{std::string{text}};
}

constexpr double no_value = std::numeric_limits<double>::quiet_NaN();

core::Sample sample(double v) {
  return core::Sample::of(v).value_or(core::Sample{});
}

/// |a - b| <= rel * max(|a|, |b|).
bool near(double a, double b, double rel = 1e-12) {
  return std::abs(a - b) <= rel * std::max(std::abs(a), std::abs(b));
}

core::Time utc(std::string_view text) {
  return core::parse_utc_datetime(text).value();
}

core::TimeSeries series(core::QuantityId q, std::optional<core::Unit> u,
                        const std::vector<double>& values) {
  core::TimeAxis axis;
  std::vector<core::Sample> samples;
  for (std::size_t i = 0; i < values.size(); ++i) {
    axis.push_back(utc("2026-10-01T00:00:00Z") +
                   std::chrono::minutes{6 * static_cast<int>(i)});
    samples.push_back(sample(values[i]));
  }
  return core::TimeSeries::make(
             std::move(axis), std::move(samples),
             core::SeriesMeta::make(
                 {.quantity = std::move(q), .label = {}, .unit = std::move(u)}))
      .value();
}

core::FileStation station(std::string_view id) {
  return core::FileStation{
      .id = core::StationKey::make(std::string{id}).value(),
      .name = core::StationText::make(std::string{id}).value(),
      .location = core::Location::make({.lat = 30.0, .lon = -88.0}).value(),
      .native = std::nullopt,
      .source = std::nullopt};
}

double value_at(const core::StationTable& t, std::size_t station,
                std::size_t column, std::size_t i) {
  return t.column(core::StationIndex{station}, core::ColumnIndex{column})[i]
      .value()
      .value_or(no_value);
}

/// Station A in metric units, station B in English ones.
std::vector<cli::StationColumns> mixed() {
  std::vector<cli::StationColumns> out;
  out.push_back(cli::StationColumns{
      .station = station("A"),
      .columns = {series(Quantity::water_level, unit("m"), {1.0, 2.0}),
                  series(Quantity::wind_speed, unit("m/s"), {10.0})}});
  out.push_back(cli::StationColumns{
      .station = station("B"),
      .columns = {series(Quantity::water_level, unit("ft"), {3.0}),
                  series(Quantity::wind_speed, unit("kt"), {20.0}),
                  series(Quantity::conductivity, unit("mS/cm"), {40.0})}});
  return out;
}

cli::InstantSeries assembled(std::vector<cli::StationColumns> stations,
                             UnitSystem system) {
  auto converted = cli::in_system(std::move(stations), system);
  REQUIRE(converted.has_value());
  auto table = cli::assemble(*std::move(converted));
  REQUIRE(table.has_value());
  return *std::move(table);
}

io::DailyAtStation daily(std::string_view id, Quantity q, std::string_view u,
                         core::usgs::StatisticId statistic, double v) {
  const std::chrono::local_days day{std::chrono::year{2026} /
                                    std::chrono::October / 1};
  return io::DailyAtStation{
      .station = station(id),
      .data = core::DailySeries::make(
                  core::SeriesMeta::make(
                      {.quantity = q, .label = "daily", .unit = unit(u)}),
                  {day}, {sample(v)}, statistic)
                  .value()};
}

}  // namespace

TEST_CASE("in_system english: mixed units at two stations",
          "[cli][series_output][units]") {
  const cli::InstantSeries out = assembled(mixed(), UnitSystem::english);
  const core::StationTable& t = out.table;
  REQUIRE(t.schema().size() == 3);
  CHECK(t.schema()[0].unit() == unit("ft"));
  CHECK(t.schema()[1].unit() == unit("kt"));
  CHECK(t.schema()[2].unit() == unit("mS/cm"));  // no English unit
  CHECK(near(value_at(t, 0, 0, 0), 1.0 / 0.3048));
  CHECK(near(value_at(t, 0, 1, 0), 10.0 * 3600.0 / 1852.0));
  // Already English: the values are as the provider sent them, bit for bit.
  CHECK(value_at(t, 1, 0, 0) == 3.0);
  CHECK(value_at(t, 1, 1, 0) == 20.0);
  CHECK(value_at(t, 1, 2, 0) == 40.0);
}

TEST_CASE("in_system metric: mixed units at two stations",
          "[cli][series_output][units]") {
  const cli::InstantSeries out = assembled(mixed(), UnitSystem::metric);
  const core::StationTable& t = out.table;
  CHECK(t.schema()[0].unit() == unit("m"));
  CHECK(t.schema()[1].unit() == unit("m/s"));
  CHECK(value_at(t, 0, 0, 1) == 2.0);
  CHECK(near(value_at(t, 1, 0, 0), 3.0 * 0.3048));
  CHECK(near(value_at(t, 1, 1, 0), 20.0 * 1852.0 / 3600.0));
}

TEST_CASE("assemble: without --units the first station's unit wins",
          "[cli][series_output][units]") {
  auto table = cli::assemble(mixed());
  REQUIRE(table.has_value());
  CHECK(table->table.schema()[0].unit() == unit("m"));
  CHECK(near(value_at(table->table, 1, 0, 0), 3.0 * 0.3048));
}

TEST_CASE("in_system: a series that cannot be converted names its station",
          "[cli][series_output][units]") {
  const UnitSystem system = GENERATE(UnitSystem::metric, UnitSystem::english);
  SECTION("no unit") {
    auto stations = mixed();
    stations[1].columns.push_back(
        series(Quantity::air_pressure, std::nullopt, {1010.0}));
    const auto out = cli::in_system(std::move(stations), system);
    REQUIRE(not out.has_value());
    CHECK(out.error() ==
          std::vector{cli::UnitRefused{.station = station("B").id,
                                       .quantity = Quantity::air_pressure,
                                       .reason = core::UnknownUnit{}}});
  }
  SECTION("a unit of another family") {
    std::vector<cli::StationColumns> stations;
    stations.push_back(cli::StationColumns{
        .station = station("C"),
        .columns = {series(Quantity::water_level, unit("ft NGVD"), {1.0})}});
    const auto out = cli::in_system(std::move(stations), system);
    REQUIRE(not out.has_value());
    REQUIRE(out.error().size() == 1);
    CHECK(out.error()[0].station == station("C").id);
    CHECK(out.error()[0].reason ==
          core::DailyUnitError{core::IncompatibleUnits{.from = unit("ft NGVD"),
                                                       .to = unit("m")}});
  }
  SECTION("every refusal is reported, in order") {
    auto stations = mixed();
    stations[0].columns.push_back(
        series(Quantity::air_pressure, std::nullopt, {1010.0}));
    stations[1].columns.push_back(
        series(Quantity::air_temperature, std::nullopt, {20.0}));
    const auto out = cli::in_system(std::move(stations), system);
    REQUIRE(not out.has_value());
    REQUIRE(out.error().size() == 2);
    CHECK(out.error()[0].station == station("A").id);
    CHECK(out.error()[1].station == station("B").id);
    CHECK(out.error()[1].quantity ==
          core::QuantityId{Quantity::air_temperature});
  }
}

TEST_CASE("in_system: daily values", "[cli][series_output][units]") {
  using core::usgs::StatisticId;
  std::vector<io::DailyAtStation> stations;
  stations.push_back(
      daily("A", Quantity::discharge, "ft3/s", StatisticId::mean(), 1000.0));
  stations.push_back(
      daily("B", Quantity::discharge, "m3/s", StatisticId::mean(), 2.0));
  const auto metric = cli::in_system(stations, UnitSystem::metric);
  REQUIRE(metric.has_value());
  CHECK((*metric)[0].data.meta().unit() == unit("m3/s"));
  CHECK(near((*metric)[0].data.samples()[0].value().value_or(no_value),
             28.316846592));
  CHECK((*metric)[1].data.samples()[0] == sample(2.0));
  CHECK((*metric)[1].data.meta().unit() == unit("m3/s"));
}

TEST_CASE("in_system: a daily sum of temperatures takes no offset",
          "[cli][series_output][units]") {
  using core::usgs::StatisticId;
  std::vector<io::DailyAtStation> sums;
  sums.push_back(daily("T", Quantity::water_temperature, "degC",
                       StatisticId::sum(), 100.0));
  const auto refused = cli::in_system(std::move(sums), UnitSystem::english);
  REQUIRE(not refused.has_value());
  CHECK(refused.error() ==
        std::vector{cli::UnitRefused{.station = station("T").id,
                                     .quantity = Quantity::water_temperature,
                                     .reason = core::StatisticNotConvertible{
                                         .statistic = StatisticId::sum(),
                                         .from = unit("degC"),
                                         .to = unit("degF")}}});
}

TEST_CASE("units: every text format names the converted unit",
          "[cli][series_output][units]") {
  struct Row {
    UnitSystem system;
    cli::TextFormat format;
    std::string level;  // how the format names the water level's unit
    std::string wind;
    std::string other;  // the level's unit in the other system: absent
  };
  const Row row = GENERATE(
      Row{UnitSystem::english, cli::TextFormat::csv, ",ft,", ",kt,", ",m,"},
      Row{UnitSystem::metric, cli::TextFormat::csv, ",m,", ",m/s,", ",ft,"},
      Row{UnitSystem::english, cli::TextFormat::json, "\"unit\":\"ft\"",
          "\"unit\":\"knot\"", "\"unit\":\"m\""},
      Row{UnitSystem::metric, cli::TextFormat::json, "\"unit\":\"m\"",
          "\"unit\":\"m s-1\"", "\"unit\":\"ft\""});
  CAPTURE(row.level);
  const auto text = cli::format_series(
      cli::SeriesData{assembled(mixed(), row.system)}, row.format, {});
  REQUIRE(text.has_value());
  CHECK(text->value.find(row.level) != std::string::npos);
  CHECK(text->value.find(row.wind) != std::string::npos);
  CHECK(text->value.find(row.other) == std::string::npos);
}

TEST_CASE("units english: IMEDS names the unit and reads back",
          "[cli][series_output][units]") {
  std::vector<cli::StationColumns> stations;
  stations.push_back(
      cli::StationColumns{.station = station("A"),
                          .columns = {series(Quantity::water_level, unit("m"),
                                             {1.0, -0.25, 3.5})}});
  stations.push_back(cli::StationColumns{
      .station = station("B"),
      .columns = {series(Quantity::water_level, unit("ft"), {2.0})}});
  const auto text = cli::format_series(
      cli::SeriesData{assembled(stations, UnitSystem::english)},
      cli::TextFormat::imeds, {});
  REQUIRE(text.has_value());
  CHECK(text->value.find("UTC    none    ft\n") != std::string::npos);

  // Back in metres, within IMEDS's six decimals.
  const auto read = io::parse_imeds(text->value, io::ReadContext{});
  REQUIRE(read.has_value());
  const core::StationTable& t = read->value.table;
  REQUIRE(t.schema()[0].unit() == unit("ft"));
  const auto metres = core::convert(t, core::ColumnIndex{0}, unit("m"));
  REQUIRE(metres.has_value());
  const std::vector<double> expected{1.0, -0.25, 3.5};
  for (std::size_t i = 0; i < expected.size(); ++i) {
    CHECK(near(value_at(*metres, 0, 0, i), expected[i], 1e-6));
  }
  CHECK(value_at(t, 1, 0, 0) == 2.0);
}

TEST_CASE("units metric: station netCDF stores and names metres",
          "[cli][series_output][units]") {
  const mov::test::ScratchDir dir;
  const auto parsed = core::GenericQuantity::parse(
      {.token = "gage_height", .standard_name = ""});
  REQUIRE(parsed.has_value());
  const core::QuantityId gage = parsed.value_or(core::GenericQuantity{});
  std::vector<cli::StationColumns> stations;
  stations.push_back(
      cli::StationColumns{.station = station("A"),
                          .columns = {series(gage, unit("ft"), {10.0, 12.5})}});
  const cli::FileOutput output{.path = dir.path() / "gage.nc",
                               .format = cli::OutputFormat::netcdf};
  const auto written = cli::write_series(
      output, cli::SeriesData{assembled(stations, UnitSystem::metric)},
      std::chrono::sys_seconds{}, core::StopToken{});
  REQUIRE(written.has_value());
  const auto read = io::read_station_netcdf(output.path, io::AllStations{},
                                            io::ReadContext{});
  REQUIRE(read.has_value());
  const core::StationTable& t = read->value.table;
  CHECK(t.schema()[0].unit() == unit("m"));
  CHECK(near(value_at(t, 0, 0, 0), 3.048));
  CHECK(near(value_at(t, 0, 0, 1), 3.81));
}

TEST_CASE("describe: why --units could not convert", "[cli][describe][units]") {
  using core::usgs::StatisticId;
  const auto key = station("8729840").id;
  const cli::Diagnostic none =
      cli::describe(cli::UnitRefused{.station = key,
                                     .quantity = Quantity::air_pressure,
                                     .reason = core::UnknownUnit{}},
                    UnitSystem::metric);
  CHECK(none.severity == cli::Severity::error);
  CHECK(none.code == "unit_not_converted");
  CHECK(none.subject == "8729840");
  CHECK(none.message ==
        "station 8729840: its air_pressure cannot be written in --units "
        "metric: it has no unit to convert from");
  CHECK(cli::describe(
            cli::UnitRefused{
                .station = key,
                .quantity = Quantity::water_level,
                .reason = core::IncompatibleUnits{.from = unit("degC"),
                                                  .to = unit("m")}},
            UnitSystem::english)
            .message ==
        "station 8729840: its water_level cannot be written in --units "
        "english: its unit \xC2\xB0"
        "C is not a unit of that quantity, which "
        "is measured in units such as m");
  CHECK(cli::describe(cli::UnitRefused{.station = key,
                                       .quantity = Quantity::water_temperature,
                                       .reason =
                                           core::StatisticNotConvertible{
                                               .statistic = StatisticId::sum(),
                                               .from = unit("degC"),
                                               .to = unit("degF")}},
                      UnitSystem::english)
            .message.find("its daily statistic 00006 does not convert from "
                          "\xC2\xB0"
                          "C to \xC2\xB0"
                          "F") != std::string::npos);
}

TEST_CASE("on_unit_scale: core and the station netCDF writer agree",
          "[cli][units]") {
  // Every statistic code the writer has a cell method for.
  std::size_t mapped = 0;
  for (int code = 0; code < 100000; ++code) {
    const auto statistic =
        core::usgs::StatisticId::make(std::format("{:05}", code)).value();
    if (const auto method = io::daily_cell_method(statistic)) {
      ++mapped;
      CAPTURE(code);
      CHECK(core::on_unit_scale(statistic) == io::on_unit_scale(*method));
    }
  }
  CHECK(mapped == 7);
}

TEST_CASE("format_series stops on the flag", "[cli][series_output]") {
  std::vector<cli::StationColumns> stations;
  stations.push_back(cli::StationColumns{
      .station = station("A"),
      .columns = {series(Quantity::water_level, unit("m"), {1.0, 2.0})}});
  const auto text = cli::format_series(
      cli::SeriesData{assembled(stations, UnitSystem::metric)},
      cli::TextFormat::csv, core::StopToken{[] { return true; }});
  REQUIRE(not text.has_value());
  CHECK(std::holds_alternative<io::Cancelled>(text.error()));
}
