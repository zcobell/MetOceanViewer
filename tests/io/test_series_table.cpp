// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Stations' series as one table (mov/io/series_table.hpp): assemble's
// schema, axes, units and datums, each AssembleError alternative and their
// order, and in_system's conversions and refusals.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/series_table.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/test/must.hpp"
#include "mov/test/scratch_dir.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
using core::Quantity;
using core::UnitSystem;
using core::VerticalDatum;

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

/// A series of `values` at `times`.
core::TimeSeries series(core::QuantityId q, std::optional<core::Unit> u,
                        const std::vector<std::string_view>& times,
                        const std::vector<double>& values) {
  core::TimeAxis axis;
  std::vector<core::Sample> samples;
  for (std::size_t i = 0; i < values.size(); ++i) {
    axis.push_back(utc(times[i]));
    samples.push_back(sample(values[i]));
  }
  return core::TimeSeries::make(
             std::move(axis), std::move(samples),
             core::SeriesMeta::make(
                 {.quantity = std::move(q), .label = {}, .unit = std::move(u)}))
      .value();
}

/// A series of `values` every six minutes from 2026-10-01T00:00:00Z.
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

/// A water level in metres against `datum` (none: unset).
core::TimeSeries level(std::optional<VerticalDatum> datum,
                       std::string_view u = "m") {
  core::TimeSeries s = series(Quantity::water_level, unit(u), {1.0, 2.0});
  if (not datum) {
    return s;
  }
  return std::move(s).assume_datum(*datum).value();
}

std::string name(std::optional<VerticalDatum> datum) {
  return datum ? std::string{core::to_string(*datum)} : "unset";
}

core::FileStation station(std::string_view id) {
  return core::FileStation{
      .id = core::StationKey::make(std::string{id}).value(),
      .name = core::StationText::make(std::string{id}).value(),
      .location = core::Location::make({.lat = 30.0, .lon = -88.0}).value(),
      .native = std::nullopt,
      .source = std::nullopt};
}

core::StationKey key(std::string_view id) { return station(id).id; }

io::StationColumns at(std::string_view id,
                      std::vector<core::TimeSeries> columns) {
  return io::StationColumns{.station = station(id),
                            .columns = std::move(columns)};
}

/// The stations, each with its columns, as assemble takes them.
std::vector<io::StationColumns> stations(
    std::vector<std::pair<std::string_view, std::vector<core::TimeSeries>>>
        each) {
  std::vector<io::StationColumns> out;
  out.reserve(each.size());
  for (auto& [id, columns] : each) {
    out.push_back(at(id, std::move(columns)));
  }
  return out;
}

double value_at(const core::StationTable& t, std::size_t station,
                std::size_t column, std::size_t i) {
  return t.column(core::StationIndex{station}, core::ColumnIndex{column})[i]
      .value()
      .value_or(no_value);
}

/// Station A in metric units, station B in English ones.
std::vector<io::StationColumns> mixed() {
  std::vector<io::StationColumns> out;
  out.push_back(at("A", {series(Quantity::water_level, unit("m"), {1.0, 2.0}),
                         series(Quantity::wind_speed, unit("m/s"), {10.0})}));
  out.push_back(
      at("B", {series(Quantity::water_level, unit("ft"), {3.0}),
               series(Quantity::wind_speed, unit("kt"), {20.0}),
               series(Quantity::conductivity, unit("mS/cm"), {40.0})}));
  return out;
}

io::InstantSeries assembled(std::vector<io::StationColumns> stations,
                            UnitSystem system) {
  auto converted = io::in_system(std::move(stations), system);
  REQUIRE(converted.has_value());
  auto table = io::assemble(*std::move(converted));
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

// ---- assemble ---------------------------------------------------------------

TEST_CASE("assemble: one table, union axes, units of the first station",
          "[io][series_table]") {
  std::vector<io::StationColumns> in;
  in.push_back(at("A", {series(Quantity::water_level, unit("m"),
                               {"2026-10-01T00:00:00Z", "2026-10-01T00:06:00Z"},
                               {1.0, 2.0}),
                        series(Quantity::air_temperature, unit("degC"),
                               {"2026-10-01T00:06:00Z", "2026-10-01T00:12:00Z"},
                               {20.0, 21.0})}));
  in.push_back(io::StationColumns{
      .station = station("B"),
      .columns = {series(Quantity::water_level, unit("ft"),
                         {"2026-10-01T00:00:00Z"}, {1.0})},
      .sublocation = core::usgs::Sublocation::make("Headwater").value()});
  const auto out = io::assemble(std::move(in));
  REQUIRE(out.has_value());
  const auto& t = out->table;
  REQUIRE(t.size() == 2);
  REQUIRE(t.schema().size() == 2);
  CHECK(t.times(core::StationIndex{0}).size() == 3);
  const auto a_level = t.column(core::StationIndex{0}, core::ColumnIndex{0});
  CHECK(a_level[0] == sample(1.0));
  CHECK(a_level[2] == core::Sample{core::Missing{}});
  CHECK(near(value_at(t, 1, 0, 0), 0.3048));
  const auto b_air = t.column(core::StationIndex{1}, core::ColumnIndex{1});
  CHECK(b_air[0] == core::Sample{core::Missing{}});
  REQUIRE(out->sublocations.size() == 1);
  CHECK(out->sublocations[0] ==
        io::ColumnSublocation{
            .station = core::StationIndex{1},
            .column = core::ColumnIndex{0},
            .sublocation = core::usgs::Sublocation::make("Headwater").value()});
}

TEST_CASE("assemble: no stations is the empty table", "[io][series_table]") {
  const auto out = io::assemble({});
  REQUIRE(out.has_value());
  CHECK(out->table.size() == 0);
  CHECK(out->table.schema().empty());
  CHECK(out->sublocations.empty());
}

TEST_CASE("assemble: a later station's unit is converted to the first's",
          "[io][series_table]") {
  auto table = io::assemble(mixed());
  REQUIRE(table.has_value());
  CHECK(table->table.schema()[0].unit() == unit("m"));
  CHECK(near(value_at(table->table, 1, 0, 0), 3.0 * 0.3048));
}

TEST_CASE("assemble: a unit that does not convert is UnitConflict",
          "[io][series_table]") {
  struct Row {
    std::optional<core::Unit> first;
    std::optional<core::Unit> later;
  };
  // Another family, or a unit at one station and none at the other, either
  // way round: no unit converts only to no unit.
  const Row row = GENERATE(Row{.first = unit("m"), .later = unit("degC")},
                           Row{.first = std::nullopt, .later = unit("m")},
                           Row{.first = unit("m"), .later = std::nullopt});
  const auto text = [](const std::optional<core::Unit>& u) {
    return u ? std::string{core::symbol(*u)} : std::string{"none"};
  };
  CAPTURE(text(row.first), text(row.later));
  const auto out = io::assemble(
      stations({{"A", {series(Quantity::water_level, row.first, {1.0})}},
                {"B", {series(Quantity::water_level, row.later, {1.0})}}}));
  REQUIRE(not out.has_value());
  CHECK(out.error() ==
        io::AssembleError{io::UnitConflict{.station = key("B"),
                                           .quantity = Quantity::water_level,
                                           .found = row.later,
                                           .first_station = key("A"),
                                           .expected = row.first}});
}

TEST_CASE("assemble: no unit at every station is one unitless variable",
          "[io][series_table]") {
  const auto out = io::assemble(
      stations({{"A", {series(Quantity::water_level, std::nullopt, {1.0})}},
                {"B", {series(Quantity::water_level, std::nullopt, {2.0})}}}));
  REQUIRE(out.has_value());
  CHECK(not out->table.schema()[0].unit());
  CHECK(value_at(out->table, 1, 0, 0) == 2.0);
}

TEST_CASE("assemble: a station with a quantity twice is DuplicateQuantity",
          "[io][series_table]") {
  SECTION("at the first station") {
    const auto out = io::assemble(
        stations({{"A",
                   {series(Quantity::wind_speed, unit("m/s"), {1.0}),
                    series(Quantity::wind_speed, unit("m/s"), {2.0})}}}));
    REQUIRE(not out.has_value());
    CHECK(out.error() ==
          io::AssembleError{io::DuplicateQuantity{
              .station = key("A"), .quantity = Quantity::wind_speed}});
  }
  SECTION("at a later station, whatever its units") {
    const auto out = io::assemble(
        stations({{"A", {series(Quantity::wind_speed, unit("m/s"), {1.0})}},
                  {"B",
                   {series(Quantity::air_pressure, unit("hPa"), {1010.0}),
                    series(Quantity::wind_speed, unit("kt"), {2.0}),
                    series(Quantity::wind_speed, unit("degC"), {3.0})}}}));
    REQUIRE(not out.has_value());
    CHECK(out.error() ==
          io::AssembleError{io::DuplicateQuantity{
              .station = key("B"), .quantity = Quantity::wind_speed}});
  }
  SECTION("one quantity at each of two stations is not a duplicate") {
    CHECK(io::assemble(
              stations(
                  {{"A", {series(Quantity::wind_speed, unit("m/s"), {1.0})}},
                   {"B", {series(Quantity::wind_speed, unit("m/s"), {2.0})}}}))
              .has_value());
  }
}

TEST_CASE("assemble: a datum other than the first station's is DatumConflict",
          "[io][series_table]") {
  struct Row {
    std::optional<VerticalDatum> first;
    std::optional<VerticalDatum> later;
  };
  const Row row = GENERATE(
      Row{.first = VerticalDatum::mllw, .later = VerticalDatum::navd88},
      Row{.first = VerticalDatum::navd88, .later = VerticalDatum::stnd},
      Row{.first = VerticalDatum::stnd, .later = VerticalDatum::msl},
      // Known at one station and unset at the other, either way round.
      Row{.first = VerticalDatum::mllw, .later = std::nullopt},
      Row{.first = std::nullopt, .later = VerticalDatum::mllw});
  CAPTURE(name(row.first), name(row.later));
  const auto out = io::assemble(
      stations({{"A", {level(row.first)}}, {"B", {level(row.later, "ft")}}}));
  REQUIRE(not out.has_value());
  CHECK(out.error() ==
        io::AssembleError{io::DatumConflict{.station = key("B"),
                                            .quantity = Quantity::water_level,
                                            .found = row.later,
                                            .first_station = key("A"),
                                            .expected = row.first}});
}

TEST_CASE("assemble: equal datums make one variable with that datum",
          "[io][series_table]") {
  // STND is each station's own zero: one STND variable labels every
  // station's column truly (a fetch of USGS 00065 gage heights at several
  // sites, or CO-OPS --datum stnd). So does an unset datum.
  const std::optional<VerticalDatum> datum = GENERATE(
      std::optional{VerticalDatum::mllw}, std::optional{VerticalDatum::stnd},
      std::optional<VerticalDatum>{});
  CAPTURE(name(datum));
  const auto out = io::assemble(stations(
      {{"A", {level(datum)}}, {"B", {level(datum, "ft")}}, {"C", {}}}));
  REQUIRE(out.has_value());
  REQUIRE(out->table.schema().size() == 1);
  CHECK(out->table.schema()[0].datum() == datum);
  CHECK(near(value_at(out->table, 1, 0, 1), 2.0 * 0.3048));
}

TEST_CASE("assemble: a quantity without a datum never conflicts",
          "[io][series_table]") {
  REQUIRE(not core::datum_applicable(Quantity::wind_speed));
  CHECK(
      io::assemble(
          stations({{"A", {series(Quantity::wind_speed, unit("m/s"), {1.0})}},
                    {"B", {series(Quantity::wind_speed, unit("kt"), {2.0})}}}))
          .has_value());
}

TEST_CASE("assemble: the first failing column is the error",
          "[io][series_table]") {
  SECTION("columns in order: a unit conflict before a datum conflict") {
    const auto out = io::assemble(
        stations({{"A",
                   {level(VerticalDatum::mllw),
                    series(Quantity::wind_speed, unit("m/s"), {1.0})}},
                  {"B",
                   {series(Quantity::wind_speed, unit("degC"), {1.0}),
                    level(VerticalDatum::navd88)}}}));
    REQUIRE(not out.has_value());
    CHECK(std::holds_alternative<io::UnitConflict>(out.error()));
  }
  SECTION("in one column: the duplicate, then the datum, then the unit") {
    const auto out =
        io::assemble(stations({{"A", {level(VerticalDatum::mllw)}},
                               {"B",
                                {level(VerticalDatum::navd88, "degC"),
                                 level(VerticalDatum::mllw)}}}));
    REQUIRE(not out.has_value());
    CHECK(std::holds_alternative<io::DatumConflict>(out.error()));
    const auto twice =
        io::assemble(stations({{"A", {level(VerticalDatum::mllw)}},
                               {"B",
                                {level(VerticalDatum::mllw),
                                 level(VerticalDatum::navd88, "degC")}}}));
    REQUIRE(not twice.has_value());
    CHECK(std::holds_alternative<io::DuplicateQuantity>(twice.error()));
  }
  SECTION("an earlier station's error wins") {
    const auto out =
        io::assemble(stations({{"A", {level(VerticalDatum::mllw)}},
                               {"B", {level(VerticalDatum::navd88)}},
                               {"C", {level(VerticalDatum::mllw, "degC")}}}));
    REQUIRE(not out.has_value());
    CHECK(out.error() == io::AssembleError{io::DatumConflict{
                             .station = key("B"),
                             .quantity = Quantity::water_level,
                             .found = VerticalDatum::navd88,
                             .first_station = key("A"),
                             .expected = VerticalDatum::mllw}});
  }
  SECTION("the first station is the first with the quantity") {
    const auto out =
        io::assemble(stations({{"A", {}},
                               {"B", {level(VerticalDatum::mllw)}},
                               {"C", {level(VerticalDatum::navd88)}}}));
    REQUIRE(not out.has_value());
    const auto* conflict = std::get_if<io::DatumConflict>(&out.error());
    REQUIRE(conflict != nullptr);
    CHECK(conflict->station == key("C"));
    CHECK(conflict->first_station == key("B"));
  }
}

TEST_CASE("assemble: one token, two generic quantities is QuantityConflict",
          "[io][series_table]") {
  // A schema keys on the token (mov/core/quantity.hpp): two generic
  // quantities that share one but differ in standard name are two
  // quantities the table could not tell apart.
  const auto generic = [](std::string_view standard_name) {
    return core::QuantityId{
        core::GenericQuantity::parse(
            {.token = "gage_height", .standard_name = standard_name})
            .value()};
  };
  SECTION("at two stations") {
    const auto out = io::assemble(
        stations({{"A", {series(generic("a"), unit("m"), {1.0})}},
                  {"B", {series(generic("b"), unit("m"), {2.0})}}}));
    REQUIRE(not out.has_value());
    CHECK(out.error() ==
          io::AssembleError{io::QuantityConflict{.station = key("B"),
                                                 .token = "gage_height",
                                                 .first_station = key("A")}});
  }
  SECTION("before the datum and the unit") {
    const auto out = io::assemble(
        stations({{"A", {series(generic("a"), unit("m"), {1.0})}},
                  {"B",
                   {std::move(series(generic("b"), unit("degC"), {2.0}))
                        .assume_datum(VerticalDatum::navd88)
                        .value()}}}));
    REQUIRE(not out.has_value());
    CHECK(std::holds_alternative<io::QuantityConflict>(out.error()));
  }
  SECTION("after the duplicate") {
    const auto out =
        io::assemble(stations({{"A",
                                {series(generic("a"), unit("m"), {1.0}),
                                 series(generic("b"), unit("m"), {2.0})}}}));
    REQUIRE(not out.has_value());
    CHECK(out.error() == io::AssembleError{io::DuplicateQuantity{
                             .station = key("A"), .quantity = generic("b")}});
  }
  SECTION("one standard name at two stations is one variable") {
    const auto out = io::assemble(
        stations({{"A", {series(generic("a"), unit("m"), {1.0})}},
                  {"B", {series(generic("a"), unit("ft"), {1.0})}}}));
    REQUIRE(out.has_value());
    REQUIRE(out->table.schema().size() == 1);
    CHECK(out->table.schema()[0].quantity() == generic("a"));
    CHECK(near(value_at(out->table, 1, 0, 0), 0.3048));
  }
}

TEST_CASE("the rules' representatives do not grow with the stations",
          "[io][series_table]") {
  // Every rule scans them for every column, so their number is what a table of
  // many stations costs (it was every earlier column, quadratic).
  const core::QuantityId generic{mov::test::must(core::GenericQuantity::parse(
      {.token = "gage_height", .standard_name = ""}))};
  const auto meta = [](core::QuantityId q, std::string_view label) {
    return core::SeriesMeta::make(
        {.quantity = std::move(q), .label = std::string{label}});
  };
  const std::vector metas{meta(Quantity::water_level, ""), meta(generic, ""),
                          meta(generic, "gage_height"),  // its token: no label
                          meta(generic, "Stage"),
                          meta(Quantity::water_level, "Water level")};
  const core::StationKey id = key("A");
  std::vector<io::TableColumn> kept;
  for (int station = 0; station < 100; ++station) {
    for (const core::SeriesMeta& m : metas) {
      io::add_representative(kept, {.station = &id, .meta = &m});
    }
  }
  std::vector<const core::SeriesMeta*> kept_metas;
  std::ranges::transform(kept, std::back_inserter(kept_metas),
                         &io::TableColumn::meta);
  CHECK(kept_metas == std::vector<const core::SeriesMeta*>{
                          metas.data(), &metas[1], &metas[3], &metas[4]});
}

TEST_CASE("assemble: a label is held against the first station that has one",
          "[io][series_table]") {
  const auto stage = [](std::string_view label) {
    const core::QuantityId generic{mov::test::must(core::GenericQuantity::parse(
        {.token = "gage_height", .standard_name = ""}))};
    return core::TimeSeries::make(
               {utc("2026-10-01T00:00:00Z")}, {sample(1.0)},
               core::SeriesMeta::make({.quantity = generic,
                                       .label = std::string{label},
                                       .unit = unit("m")}))
        .value();
  };
  const auto out = io::assemble(stations({{"A", {stage("")}},
                                          {"B", {stage("Stage")}},
                                          {"C", {stage("Stage")}},
                                          {"D", {stage("")}},
                                          {"E", {stage("Pool stage")}}}));
  REQUIRE(not out.has_value());
  CHECK(out.error() ==
        io::AssembleError{io::QuantityConflict{.station = key("E"),
                                               .token = "gage_height",
                                               .first_station = key("B")}});
}

TEST_CASE("assemble: a variable has the label all its series have",
          "[io][series_table]") {
  const auto labelled = [](core::QuantityId q, std::string_view label) {
    const core::TimeSeries s = series(std::move(q), unit("m"), {1.0});
    return core::TimeSeries::make({s.times().begin(), s.times().end()},
                                  {s.samples().begin(), s.samples().end()},
                                  s.meta().with_label(std::string{label}))
        .value();
  };
  const auto label_of = [&](const core::QuantityId& q, std::string_view a,
                            std::string_view b) {
    const auto out = io::assemble(
        stations({{"A", {labelled(q, a)}}, {"B", {labelled(q, b)}}}));
    return out ? std::string{out->table.schema()[0].label()} : "refused";
  };
  const core::QuantityId level{Quantity::water_level};
  const core::QuantityId sensor{mov::test::must(
      core::GenericQuantity::parse({.token = "sensor1", .standard_name = ""}))};
  // A registry quantity is known without its label.
  CHECK(label_of(level, "Gage height", "Gage height") == "Gage height");
  CHECK(label_of(level, "Gage height", "Water level").empty());
  CHECK(label_of(level, "Gage height", "").empty());
  CHECK(label_of(level, "", "Gage height").empty());
  // A generic one is what its label says: two labels are two quantities, and
  // a label is no claim about a series that has none.
  CHECK(label_of(sensor, "Salinity", "Salinity") == "Salinity");
  CHECK(label_of(sensor, "Salinity", "").empty());
  // The token as a label says no more than the token does.
  CHECK(label_of(sensor, "Salinity", "sensor1").empty());
  CHECK(label_of(sensor, "sensor1", "Salinity").empty());
  const io::AssembleError two{io::QuantityConflict{
      .station = key("B"), .token = "sensor1", .first_station = key("A")}};
  const auto out =
      io::assemble(stations({{"A", {labelled(sensor, "Salinity")}},
                             {"B", {labelled(sensor, "Turbidity")}}}));
  REQUIRE(not out.has_value());
  CHECK(out.error() == two);
  // Also when the first of the token has no label.
  const auto third =
      io::assemble(stations({{"0", {labelled(sensor, "")}},
                             {"A", {labelled(sensor, "Salinity")}},
                             {"B", {labelled(sensor, "Turbidity")}}}));
  REQUIRE(not third.has_value());
  CHECK(third.error() == two);
}

TEST_CASE("assemble: a series without a label joins others after a round trip",
          "[io][series_table]") {
  const core::QuantityId sensor{mov::test::must(
      core::GenericQuantity::parse({.token = "sensor1", .standard_name = ""}))};
  const core::TimeSeries bare = series(sensor, unit("m"), {1.0});
  const auto salinity =
      core::TimeSeries::make({bare.times().begin(), bare.times().end()},
                             {bare.samples().begin(), bare.samples().end()},
                             bare.meta().with_label("Salinity"))
          .value();
  const mov::test::ScratchDir dir;
  const auto path = dir / "bare.nc";
  const auto written = io::assemble(stations({{"A", {bare}}}));
  REQUIRE(written.has_value());
  REQUIRE(io::write_station_netcdf(path, written->table, {},
                                   std::chrono::sys_seconds{})
              .has_value());
  const auto read = io::read_station_netcdf(path, io::AllStations{}, {});
  REQUIRE(read.has_value());
  const core::StationTable& table = read->value.table;
  REQUIRE(table.size() == 1);
  // The writer names the variable by its token, and that is what is read.
  CHECK(table.schema()[0].label() == "sensor1");
  const auto times = table.times(core::StationIndex{0});
  const auto samples =
      table.column(core::StationIndex{0}, core::ColumnIndex{0});
  const auto reloaded = core::TimeSeries::make({times.begin(), times.end()},
                                               {samples.begin(), samples.end()},
                                               table.schema()[0])
                            .value();
  CHECK(io::assemble(stations({{"A", {reloaded}}, {"B", {salinity}}}))
            .has_value());
  CHECK(io::assemble(stations({{"B", {salinity}}, {"A", {reloaded}}}))
            .has_value());
}

TEST_CASE("assemble: what the table refuses is TableError",
          "[io][series_table]") {
  const auto out = io::assemble(
      stations({{"A", {series(Quantity::wind_speed, unit("m/s"), {1.0})}},
                {"A", {series(Quantity::wind_speed, unit("m/s"), {2.0})}}}));
  REQUIRE(not out.has_value());
  CHECK(out.error() == io::AssembleError{core::TableError{core::StationError{
                           .station = core::StationIndex{1},
                           .fault = core::DuplicateStationId{}}}});
}

// ---- in_system --------------------------------------------------------------

TEST_CASE("in_system english: mixed units at two stations",
          "[io][series_table][units]") {
  const io::InstantSeries out = assembled(mixed(), UnitSystem::english);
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
          "[io][series_table][units]") {
  const io::InstantSeries out = assembled(mixed(), UnitSystem::metric);
  const core::StationTable& t = out.table;
  CHECK(t.schema()[0].unit() == unit("m"));
  CHECK(t.schema()[1].unit() == unit("m/s"));
  CHECK(value_at(t, 0, 0, 1) == 2.0);
  CHECK(near(value_at(t, 1, 0, 0), 3.0 * 0.3048));
  CHECK(near(value_at(t, 1, 1, 0), 20.0 * 1852.0 / 3600.0));
}

TEST_CASE("in_system: a series that cannot be converted names its station",
          "[io][series_table][units]") {
  const UnitSystem system = GENERATE(UnitSystem::metric, UnitSystem::english);
  SECTION("no unit") {
    auto in = mixed();
    in[1].columns.push_back(
        series(Quantity::air_pressure, std::nullopt, {1010.0}));
    const auto out = io::in_system(std::move(in), system);
    REQUIRE(not out.has_value());
    CHECK(out.error() ==
          std::vector{io::UnitRefused{.station = key("B"),
                                      .quantity = Quantity::air_pressure,
                                      .reason = core::UnknownUnit{}}});
  }
  SECTION("a unit of another family") {
    const auto out = io::in_system(
        stations(
            {{"C", {series(Quantity::water_level, unit("ft NGVD"), {1.0})}}}),
        system);
    REQUIRE(not out.has_value());
    REQUIRE(out.error().size() == 1);
    CHECK(out.error()[0].station == key("C"));
    CHECK(out.error()[0].reason ==
          core::DailyUnitError{core::IncompatibleUnits{.from = unit("ft NGVD"),
                                                       .to = unit("m")}});
  }
  SECTION("every refusal is reported, in order") {
    auto in = mixed();
    in[0].columns.push_back(
        series(Quantity::air_pressure, std::nullopt, {1010.0}));
    in[1].columns.push_back(
        series(Quantity::air_temperature, std::nullopt, {20.0}));
    const auto out = io::in_system(std::move(in), system);
    REQUIRE(not out.has_value());
    REQUIRE(out.error().size() == 2);
    CHECK(out.error()[0].station == key("A"));
    CHECK(out.error()[1].station == key("B"));
    CHECK(out.error()[1].quantity ==
          core::QuantityId{Quantity::air_temperature});
  }
}

TEST_CASE("in_system: daily values", "[io][series_table][units]") {
  using core::usgs::StatisticId;
  std::vector<io::DailyAtStation> in;
  in.push_back(
      daily("A", Quantity::discharge, "ft3/s", StatisticId::mean(), 1000.0));
  in.push_back(
      daily("B", Quantity::discharge, "m3/s", StatisticId::mean(), 2.0));
  const auto metric = io::in_system(in, UnitSystem::metric);
  REQUIRE(metric.has_value());
  CHECK((*metric)[0].data.meta().unit() == unit("m3/s"));
  CHECK(near((*metric)[0].data.samples()[0].value().value_or(no_value),
             28.316846592));
  CHECK((*metric)[1].data.samples()[0] == sample(2.0));
  CHECK((*metric)[1].data.meta().unit() == unit("m3/s"));
}

TEST_CASE("in_system: a daily sum of temperatures takes no offset",
          "[io][series_table][units]") {
  using core::usgs::StatisticId;
  std::vector<io::DailyAtStation> sums;
  sums.push_back(daily("T", Quantity::water_temperature, "degC",
                       StatisticId::sum(), 100.0));
  const auto refused = io::in_system(std::move(sums), UnitSystem::english);
  REQUIRE(not refused.has_value());
  CHECK(refused.error() ==
        std::vector{io::UnitRefused{.station = key("T"),
                                    .quantity = Quantity::water_temperature,
                                    .reason = core::StatisticNotConvertible{
                                        .statistic = StatisticId::sum(),
                                        .from = unit("degC"),
                                        .to = unit("degF")}}});
}
