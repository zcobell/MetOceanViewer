// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// derived_columns and derive (mov/core/vector_columns.hpp). The expected
// speeds and bearings are worked out by hand: a wind from the north blows to
// the south, so its u is 0 and its v is negative.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/detail/numeric.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/core/vector_columns.hpp"
#include "mov/core/vector_series.hpp"
#include "mov/test/must.hpp"
#include "test_helpers.hpp"

using mov::core::Column;
using mov::core::ColumnIndex;
using mov::core::degree;
using mov::core::derived_columns;
using mov::core::DerivedColumn;
using mov::core::Dry;
using mov::core::FileStation;
using mov::core::GenericQuantity;
using mov::core::Location;
using mov::core::Missing;
using mov::core::Quantity;
using mov::core::QuantityId;
using mov::core::Sample;
using mov::core::SeriesMeta;
using mov::core::SpeedUnit;
using mov::core::StationIndex;
using mov::core::StationKey;
using mov::core::StationRow;
using mov::core::StationTable;
using mov::core::StationText;
using mov::core::TimeAxis;
using mov::core::TimeSeries;
using mov::core::Unit;
using mov::core::Variable;
using mov::test::at_ms;
using mov::test::must;
using mov::test::near;

namespace {

constexpr Unit mps{SpeedUnit::meter_per_second};

Sample val(double v) { return must(Sample::of(v)); }

Column values(std::span<const double> v) {
  return mov::core::to_vector(v | std::views::transform(val));
}

QuantityId quantity(std::string_view token, std::string_view name) {
  if (const auto q = mov::core::parse_quantity_token(token)) {
    return *q;
  }
  return must(GenericQuantity::parse({.token = token, .standard_name = name}));
}

/// One column of a table, by its token.
struct Input {
  std::string_view token;
  std::optional<Unit> unit;
  std::vector<Column> per_station;
  /// A generic quantity's.
  std::string_view standard_name{};
};

/// A table of `inputs`; station i's times are a second apart, starting at i.
StationTable table_of(const std::vector<Input>& inputs) {
  std::vector<TimeAxis> axes;
  std::vector<StationRow> rows;
  for (const auto& [i, column] : std::views::zip(
           std::views::iota(std::size_t{0}), inputs.front().per_station)) {
    axes.push_back(mov::core::to_vector(
        std::views::iota(std::size_t{0}, column.size()) |
        std::views::transform([i](std::size_t t) {
          return at_ms(static_cast<std::int64_t>((t * 1000) + i));
        })));
    rows.push_back(
        {.station =
             FileStation{.id = *StationKey::make(std::format("{}", i)),
                         .name = StationText{},
                         .location = *Location::make({.lat = 0.0, .lon = 0.0}),
                         .native = std::nullopt,
                         .source = std::nullopt},
         .axis = i});
  }
  auto made = StationTable::make(
      mov::core::to_vector(
          inputs | std::views::transform([](const Input& in) {
            return Variable{
                .meta = SeriesMeta::make(
                    {.quantity = quantity(in.token, in.standard_name),
                     .unit = in.unit}),
                .per_station = in.per_station};
          })),
      std::move(axes), std::move(rows));
  REQUIRE(made.has_value());
  return *std::move(made);
}

/// One station's components in m/s.
StationTable pair_table(std::string_view u_token, std::string_view v_token,
                        Column u, Column v) {
  return table_of(
      {{.token = u_token, .unit = mps, .per_station = {std::move(u)}},
       {.token = v_token, .unit = mps, .per_station = {std::move(v)}}});
}

using Tokens = std::vector<std::string>;

/// The tokens of what follows from the table.
Tokens derived_tokens(const StationTable& table) {
  return mov::core::to_vector(
      derived_columns(table) |
      std::views::transform([](const DerivedColumn& column) {
        return std::string{mov::core::token(column.meta().quantity())};
      }));
}

/// The derived column named `token` at `station`.
TimeSeries derived(const StationTable& table, std::string_view token,
                   std::size_t station = 0) {
  const std::vector<DerivedColumn> columns = derived_columns(table);
  const auto found =
      std::ranges::find(columns, token, [](const DerivedColumn& column) {
        return mov::core::token(column.meta().quantity());
      });
  REQUIRE(found != columns.end());
  return mov::core::derive(table, StationIndex{station}, *found);
}

/// Its samples.
Column column(const StationTable& table, std::string_view token,
              std::size_t station = 0) {
  const TimeSeries series = derived(table, token, station);
  return {series.samples().begin(), series.samples().end()};
}

double only(const Column& samples) {
  REQUIRE(samples.size() == 1);
  return must(samples.front().value());
}

double wind_from(double u, double v) {
  return only(column(pair_table("wind_u", "wind_v", {val(u)}, {val(v)}),
                     "wind_direction"));
}

/// The way a vector points, and the bearing it comes from.
struct Way {
  double u;
  double v;
  double from;
};

constexpr std::array<Way, 8> eight_ways{{
    {.u = 0.0, .v = -1.0, .from = 0.0},
    {.u = -1.0, .v = -1.0, .from = 45.0},
    {.u = -1.0, .v = 0.0, .from = 90.0},
    {.u = -1.0, .v = 1.0, .from = 135.0},
    {.u = 0.0, .v = 1.0, .from = 180.0},
    {.u = 1.0, .v = 1.0, .from = 225.0},
    {.u = 1.0, .v = 0.0, .from = 270.0},
    {.u = 1.0, .v = -1.0, .from = 315.0},
}};

}  // namespace

TEST_CASE("wind comes from its direction", "[core][vector_columns]") {
  for (const Way& way : eight_ways) {
    CAPTURE(way.u, way.v);
    CHECK(near(wind_from(way.u, way.v), way.from));
  }
  // tan 30 degrees = 1 / sqrt 3: off the eight ways, so that an exchanged u
  // and v cannot pass.
  CHECK(near(wind_from(-1.0, -std::sqrt(3.0)), 30.0));
}

TEST_CASE("a direction is at least 0 and below 360", "[core][vector_columns]") {
  // So little off north that 360 less the angle rounds to 360.
  CHECK(wind_from(1e-16, -0.6) == 0.0);
  // Exactly north, with either sign of zero: 0, and not -0.
  for (const double zero : {0.0, -0.0}) {
    CAPTURE(std::signbit(zero));
    CHECK(wind_from(zero, -1.0) == 0.0);
    CHECK(not std::signbit(wind_from(zero, -1.0)));
    CHECK(wind_from(zero, 1.0) == 180.0);
  }
  // A degree to each side of north: 359 and 1.
  const double u = std::tan(mov::core::detail::radians_per_degree);
  CHECK(near(wind_from(u, -1.0), 359.0));
  CHECK(near(wind_from(-u, -1.0), 1.0));
}

TEST_CASE("speeds are those of 3-4-5 triangles", "[core][vector_columns]") {
  const StationTable wind = pair_table(
      "wind_u", "wind_v", {val(3.0), val(-6.0)}, {val(-4.0), val(-8.0)});
  CHECK(column(wind, "wind_speed") == Column{val(5.0), val(10.0)});
  const StationTable current =
      pair_table("current_u", "current_v", {val(0.5)}, {val(-1.2)});
  CHECK(near(only(column(current, "current_speed")), 1.3));
}

TEST_CASE("calm: the speed is 0 and there is no direction",
          "[core][vector_columns]") {
  const Column u{val(0.0), val(-0.0), val(0.0)};
  const Column v{val(0.0), val(0.0), val(-1.0)};
  const StationTable wind = pair_table("wind_u", "wind_v", u, v);
  CHECK(column(wind, "wind_speed") == Column{val(0.0), val(0.0), val(1.0)});
  CHECK(column(wind, "wind_direction") ==
        Column{Missing{}, Missing{}, val(0.0)});
}

TEST_CASE("a component that is Missing or Dry leaves no speed or direction",
          "[core][vector_columns]") {
  // The other component is 0 at the end: neither calm nor north.
  const StationTable table = pair_table(
      "wind_u", "wind_v",
      {Missing{}, val(1.0), Dry{}, val(1.0), Dry{}, Dry{}, val(0.0)},
      {val(1.0), Missing{}, val(1.0), Dry{}, Dry{}, Missing{}, Dry{}});
  const Column expected{Missing{}, Missing{}, Dry{}, Dry{},
                        Dry{},     Missing{}, Dry{}};
  CHECK(column(table, "wind_speed") == expected);
  CHECK(column(table, "wind_direction") == expected);
}

TEST_CASE("a derived column names its components, u first",
          "[core][vector_columns]") {
  const std::vector<Column> one{values(std::array{1.0})};
  const StationTable table =
      table_of({{.token = "wind_v", .unit = mps, .per_station = one},
                {.token = "air_pressure",
                 .unit = Unit{mov::core::PressureUnit::hectopascal},
                 .per_station = one},
                {.token = "wind_u", .unit = mps, .per_station = one}});
  const std::vector<DerivedColumn> derived = derived_columns(table);
  REQUIRE(derived.size() == 2);
  for (const DerivedColumn& column : derived) {
    CHECK(column.components() == std::array{ColumnIndex{2}, ColumnIndex{0}});
  }
}

TEST_CASE("the wind's come before the current's", "[core][vector_columns]") {
  const StationTable table = table_of(
      {{.token = "current_v", .unit = mps, .per_station = {{val(0.0)}}},
       {.token = "wind_u", .unit = mps, .per_station = {{val(3.0)}}},
       {.token = "water_level",
        .unit = Unit{mov::core::LengthUnit::meter},
        .per_station = {{val(9.0)}}},
       {.token = "wind_v", .unit = mps, .per_station = {{val(4.0)}}},
       {.token = "current_u", .unit = mps, .per_station = {{val(2.0)}}}});
  // A current has no direction: that of an ADCIRC file may be off
  // (docs/model-formats.md section 2.4).
  CHECK(derived_tokens(table) ==
        Tokens{"wind_speed", "wind_direction", "current_speed"});
  CHECK(only(column(table, "wind_speed")) == 5.0);
  CHECK(only(column(table, "current_speed")) == 2.0);
}

TEST_CASE("what is derived are the quantities that gauges report",
          "[core][vector_columns]") {
  const StationTable wind =
      pair_table("wind_u", "wind_v", {val(1.0)}, {val(1.0)});
  const auto of_wind = derived_columns(wind);
  REQUIRE(of_wind.size() == 2);
  CHECK(of_wind[0].meta() == SeriesMeta::make({.quantity = Quantity::wind_speed,
                                               .label = "Wind speed",
                                               .unit = mps}));
  CHECK(of_wind[1].meta() ==
        SeriesMeta::make({.quantity = Quantity::wind_direction,
                          .label = "Wind direction (from)",
                          .unit = degree()}));
  // The series says the same of itself.
  const TimeSeries speed = derived(wind, "wind_speed");
  CHECK(speed.meta() == of_wind[0].meta());
  const TimeSeries direction = derived(wind, "wind_direction");
  CHECK(direction.meta() == of_wind[1].meta());

  const auto of_current = derived_columns(
      pair_table("current_u", "current_v", {val(1.0)}, {val(1.0)}));
  REQUIRE(of_current.size() == 1);
  CHECK(of_current[0].meta() ==
        SeriesMeta::make({.quantity = must(GenericQuantity::parse(
                              {.token = "current_speed",
                               .standard_name = "sea_water_speed"})),
                          .label = "Current speed",
                          .unit = mps}));
  // It is no height.
  CHECK(not mov::core::datum_applicable(of_current[0].meta().quantity()));
}

TEST_CASE("components along a grid give a speed and no direction",
          "[core][vector_columns]") {
  const StationTable wind =
      pair_table("x_wind", "y_wind", {val(3.0)}, {val(4.0)});
  CHECK(derived_tokens(wind) == Tokens{"wind_speed"});
  CHECK(only(column(wind, "wind_speed")) == 5.0);
  const StationTable current = pair_table(
      "sea_water_x_velocity", "sea_water_y_velocity", {val(3.0)}, {val(4.0)});
  CHECK(derived_tokens(current) == Tokens{"current_speed"});
  CHECK(only(column(current, "current_speed")) == 5.0);
}

TEST_CASE("a wind given both ways has the speed of east and north",
          "[core][vector_columns]") {
  const StationTable table =
      table_of({{.token = "x_wind", .unit = mps, .per_station = {{val(6.0)}}},
                {.token = "y_wind", .unit = mps, .per_station = {{val(8.0)}}},
                {.token = "wind_u", .unit = mps, .per_station = {{val(3.0)}}},
                {.token = "wind_v", .unit = mps, .per_station = {{val(4.0)}}}});
  CHECK(derived_tokens(table) == Tokens{"wind_speed", "wind_direction"});
  CHECK(only(column(table, "wind_speed")) == 5.0);
}

TEST_CASE("components in two units of speed", "[core][vector_columns]") {
  // 1 knot is 1852 m an hour: 3600 knots are 1852 m/s.
  const StationTable table = table_of(
      {{.token = "wind_u", .unit = mps, .per_station = {{val(-1852.0)}}},
       {.token = "wind_v",
        .unit = Unit{SpeedUnit::knot},
        .per_station = {{val(-3600.0)}}}});
  const TimeSeries speed = derived(table, "wind_speed");
  CHECK(speed.meta().unit() == mps);
  CHECK(near(only(column(table, "wind_speed")), 1852.0 * std::sqrt(2.0)));
  CHECK(near(only(column(table, "wind_direction")), 45.0));
}

TEST_CASE("columns that are no speeds give nothing", "[core][vector_columns]") {
  const auto of = [](std::string_view u, std::optional<Unit> u_unit,
                     std::string_view v, std::optional<Unit> v_unit) {
    return derived_tokens(table_of(
        {{.token = u, .unit = std::move(u_unit), .per_station = {{val(3.0)}}},
         {.token = v,
          .unit = std::move(v_unit),
          .per_station = {{val(4.0)}}}}));
  };
  const auto stress = mov::core::parse_unit("m2 s-2");
  CHECK(of("wind_stress_x", stress, "wind_stress_y", stress).empty());
  CHECK(of("wind_u", stress, "wind_v", stress).empty());
  CHECK(of("wind_u", mps, "wind_v", std::nullopt).empty());
  CHECK(of("wind_u", std::nullopt, "wind_v", mps).empty());
  // Half a pair, and halves of two pairs.
  CHECK(of("wind_u", mps, "wind_gust", mps).empty());
  CHECK(of("wind_v", mps, "wind_gust", mps).empty());
  CHECK(of("wind_u", mps, "current_v", mps).empty());
  CHECK(of("wind_u", mps, "y_wind", mps).empty());
  CHECK(derived_columns(StationTable{}).empty());
}

TEST_CASE("components of which there are two do not pair",
          "[core][vector_columns]") {
  const auto with = [](std::string_view token, std::string_view standard_name) {
    return derived_tokens(
        table_of({{.token = "wind_u", .unit = mps, .per_station = {{val(3.0)}}},
                  {.token = "wind_v", .unit = mps, .per_station = {{val(4.0)}}},
                  {.token = "x_wind",
                   .unit = mps,
                   .per_station = {{val(3.0)}},
                   .standard_name = "x_wind"},
                  {.token = "y_wind",
                   .unit = mps,
                   .per_station = {{val(4.0)}},
                   .standard_name = "y_wind"},
                  {.token = token,
                   .unit = std::nullopt,
                   .per_station = {{val(9.0)}},
                   .standard_name = standard_name}}));
  };
  const Tokens both{"wind_speed", "wind_direction"};
  CHECK(with("other", "") == both);
  CHECK(with("gust", "wind_speed_of_gust") == both);
  // The grid's pair is still one.
  CHECK(with("u100", "eastward_wind") == Tokens{"wind_speed"});
  CHECK(with("v100", "northward_wind") == Tokens{"wind_speed"});
  // And the other way round.
  CHECK(with("x100", "x_wind") == both);

  const StationTable grid =
      table_of({{.token = "x_wind", .unit = mps, .per_station = {{val(3.0)}}},
                {.token = "y_wind", .unit = mps, .per_station = {{val(4.0)}}},
                {.token = "y100",
                 .unit = mps,
                 .per_station = {{val(9.0)}},
                 .standard_name = "y_wind"}});
  CHECK(derived_tokens(grid).empty());
}

TEST_CASE("a speed or direction of the file's own is not derived",
          "[core][vector_columns]") {
  const StationTable table = table_of(
      {{.token = "wind_speed", .unit = mps, .per_station = {{val(7.0)}}},
       {.token = "wind_u", .unit = mps, .per_station = {{val(3.0)}}},
       {.token = "wind_v", .unit = mps, .per_station = {{val(4.0)}}}});
  CHECK(derived_tokens(table) == Tokens{"wind_direction"});
}

TEST_CASE("each station has its own times and values",
          "[core][vector_columns]") {
  const std::array<double, 3> first_u{3.0, 0.0, 1.0};
  const std::array<double, 3> first_v{4.0, -2.0, 0.0};
  const StationTable table =
      table_of({{.token = "wind_u",
                 .unit = mps,
                 .per_station = {values(first_u), Column{}, {val(-5.0)}}},
                {.token = "wind_v",
                 .unit = mps,
                 .per_station = {values(first_v), Column{}, {val(12.0)}}}});
  CHECK(column(table, "wind_speed", 0) == Column{val(5.0), val(2.0), val(1.0)});
  CHECK(column(table, "wind_speed", 1).empty());
  CHECK(column(table, "wind_speed", 2) == Column{val(13.0)});
  for (const StationIndex i : table.stations()) {
    CAPTURE(i.value());
    const TimeSeries direction = derived(table, "wind_direction", i.value());
    CHECK(std::ranges::equal(direction.times(), table.times(i)));
  }
}

TEST_CASE("the bearings agree with VectorSeries' cartesian direction",
          "[core][vector_columns]") {
  // Counter-clockwise from east, toward: the bearing from is 270 less it.
  const auto turns = std::views::iota(-720, 720);
  const auto component = [&turns](auto f) {
    return mov::core::to_vector(turns | std::views::transform([f](int i) {
                                  const double angle =
                                      (i + 0.5) / 2.0 *
                                      mov::core::detail::radians_per_degree;
                                  return val(2.0 * f(angle));
                                }));
  };
  const StationTable table = pair_table(
      "wind_u", "wind_v", component([](double a) { return std::cos(a); }),
      component([](double a) { return std::sin(a); }));
  const auto pair = mov::core::vector_series(table, StationIndex{0},
                                             ColumnIndex{0}, ColumnIndex{1});
  REQUIRE(pair.has_value());
  const auto cartesian = pair->cartesian_direction();
  const Column bearing = column(table, "wind_direction");
  const auto agrees = [](Sample from, Sample angle) {
    const double b = must(from.value());
    return b >= 0.0 and b < 360.0 and
           std::abs(std::remainder(b - (270.0 - must(angle.value())), 360.0)) <
               1e-9;
  };
  CHECK(std::ranges::equal(bearing, cartesian.samples(), agrees));
  const auto speed = pair->magnitude();
  CHECK(std::ranges::equal(column(table, "wind_speed"), speed.samples()));
}

TEST_CASE("a speed too large for a double is Missing",
          "[core][vector_columns]") {
  const StationTable table =
      pair_table("wind_u", "wind_v", {val(1.7e308)}, {val(1.7e308)});
  CHECK(column(table, "wind_speed") == Column{Missing{}});
  CHECK(near(only(column(table, "wind_direction")), 225.0));
}

TEST_CASE("a derived column has a value where derive gives one",
          "[core][vector_columns]") {
  const Sample missing{mov::core::Missing{}};
  const Sample dry{mov::core::Dry{}};
  const std::vector<std::pair<Column, Column>> pairs{
      {{}, {}},
      {{missing, val(1.0)}, {val(1.0), missing}},
      {{val(0.0), dry}, {val(0.0), val(2.0)}},  // a calm: a speed alone
      {{missing, val(0.0), val(3.0)}, {missing, val(0.0), val(4.0)}}};
  for (const auto& [u, v] : pairs) {
    CAPTURE(u.size());
    const StationTable table = pair_table("wind_u", "wind_v", u, v);
    for (const DerivedColumn& column : derived_columns(table)) {
      const TimeSeries all = mov::core::derive(table, StationIndex{0}, column);
      CHECK(mov::core::has_value(table, StationIndex{0}, column) ==
            std::ranges::any_of(all.samples(), &Sample::is_value));
      for (std::size_t first = 0; first <= all.size(); ++first) {
        for (std::size_t count = 0; first + count <= all.size(); ++count) {
          CAPTURE(first, count);
          CHECK(mov::core::has_value(table, StationIndex{0}, column,
                                     {.first = first, .count = count}) ==
                std::ranges::any_of(all.samples().subspan(first, count),
                                    &Sample::is_value));
        }
      }
    }
  }
}

TEST_CASE("a unit that is stated for the columns makes a pair",
          "[core][vector_columns]") {
  const StationTable table = table_of(
      {{.token = "wind_u", .unit = std::nullopt, .per_station = {{val(3.0)}}},
       {.token = "wind_v", .unit = std::nullopt, .per_station = {{val(4.0)}}}});
  CHECK(derived_columns(table).empty());
  const auto stated =
      mov::core::to_vector(table.schema() | std::views::transform([](auto& m) {
                             return mov::core::SeriesMeta::make(
                                 {.quantity = m.quantity(), .unit = mps});
                           }));
  const std::vector<DerivedColumn> columns = derived_columns(stated);
  REQUIRE(columns.size() == 2);
  const TimeSeries speed =
      mov::core::derive(table, StationIndex{0}, columns.front());
  CHECK(must(speed.samples()[0].value()) == 5.0);
  CHECK(speed.meta().unit() == mps);
}
