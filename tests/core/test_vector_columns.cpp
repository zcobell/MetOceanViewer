// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// with_speed_and_direction (mov/core/vector_columns.hpp). The expected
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
using mov::core::Unit;
using mov::core::Variable;
using mov::core::with_speed_and_direction;
using mov::test::at_ms;
using mov::test::must;
using mov::test::near;

namespace {

constexpr Unit mps{SpeedUnit::meter_per_second};

Sample val(double v) { return must(Sample::of(v)); }

Column values(std::span<const double> v) {
  return mov::core::to_vector(v | std::views::transform(val));
}

QuantityId quantity(std::string_view token) {
  if (const auto q = mov::core::parse_quantity_token(token)) {
    return *q;
  }
  return must(GenericQuantity::parse({.token = token, .standard_name = ""}));
}

/// One column of a table, by its token.
struct Input {
  std::string_view token;
  std::optional<Unit> unit;
  std::vector<Column> per_station;
};

/// A table of `inputs`; station i's times are a second apart, starting at i.
StationTable table_of(const std::vector<Input>& inputs) {
  std::vector<TimeAxis> axes;
  std::vector<StationRow> rows;
  for (const auto& [i, column] :
       std::views::zip(std::views::iota(std::size_t{0}),
                       inputs.front().per_station)) {
    axes.push_back(mov::core::to_vector(
        std::views::iota(std::size_t{0}, column.size()) |
        std::views::transform([i](std::size_t t) {
          return at_ms(static_cast<std::int64_t>((t * 1000) + i));
        })));
    rows.push_back(
        {.station = FileStation{.id = *StationKey::make(std::format("{}", i)),
                                .name = StationText{},
                                .location = *Location::make(
                                    {.lat = 0.0, .lon = 0.0}),
                                .native = std::nullopt,
                                .source = std::nullopt},
         .axis = i});
  }
  auto made = StationTable::make(
      mov::core::to_vector(inputs | std::views::transform([](const Input& in) {
                             return Variable{
                                 .meta = SeriesMeta::make(
                                     {.quantity = quantity(in.token),
                                      .unit = in.unit}),
                                 .per_station = in.per_station};
                           })),
      std::move(axes), std::move(rows));
  REQUIRE(made.has_value());
  return *std::move(made);
}

/// One station's components in m/s, with their speed and direction.
StationTable derived(std::string_view u_token, std::string_view v_token,
                     Column u, Column v) {
  return with_speed_and_direction(table_of(
      {{.token = u_token, .unit = mps, .per_station = {std::move(u)}},
       {.token = v_token, .unit = mps, .per_station = {std::move(v)}}}));
}

std::vector<std::string> tokens(const StationTable& table) {
  return mov::core::to_vector(
      table.schema() | std::views::transform([](const SeriesMeta& meta) {
        return std::string{mov::core::token(meta.quantity())};
      }));
}

/// The samples of the column named `token` at `station`.
Column column(const StationTable& table, std::string_view token,
              std::size_t station = 0) {
  const auto samples = table.column(StationIndex{station},
                                    must(table.column_of(quantity(token))));
  return {samples.begin(), samples.end()};
}

double only(const Column& samples) {
  REQUIRE(samples.size() == 1);
  return must(samples.front().value());
}

double wind_from(double u, double v) {
  return only(column(derived("wind_u", "wind_v", {val(u)}, {val(v)}),
                     "wind_direction"));
}

double current_to(double u, double v) {
  return only(column(derived("current_u", "current_v", {val(u)}, {val(v)}),
                     "current_direction"));
}

/// The way a vector points, and the two bearings it has.
struct Way {
  double u;
  double v;
  double from;
  double to;
};

constexpr std::array<Way, 8> eight_ways{{
    {.u = 0.0, .v = -1.0, .from = 0.0, .to = 180.0},
    {.u = -1.0, .v = -1.0, .from = 45.0, .to = 225.0},
    {.u = -1.0, .v = 0.0, .from = 90.0, .to = 270.0},
    {.u = -1.0, .v = 1.0, .from = 135.0, .to = 315.0},
    {.u = 0.0, .v = 1.0, .from = 180.0, .to = 0.0},
    {.u = 1.0, .v = 1.0, .from = 225.0, .to = 45.0},
    {.u = 1.0, .v = 0.0, .from = 270.0, .to = 90.0},
    {.u = 1.0, .v = -1.0, .from = 315.0, .to = 135.0},
}};

}  // namespace

TEST_CASE("wind comes from its direction, a current goes to it",
          "[core][vector_columns]") {
  for (const Way& way : eight_ways) {
    CAPTURE(way.u, way.v);
    CHECK(near(wind_from(way.u, way.v), way.from));
    CHECK(near(current_to(way.u, way.v), way.to));
  }
  // tan 30 degrees = 1 / sqrt 3: off the eight ways, so that an exchanged u
  // and v cannot pass.
  CHECK(near(wind_from(-1.0, -std::sqrt(3.0)), 30.0));
  CHECK(near(current_to(1.0, std::sqrt(3.0)), 30.0));
}

TEST_CASE("a direction is at least 0 and below 360", "[core][vector_columns]") {
  // So little off north that 360 less the angle rounds to 360.
  CHECK(wind_from(1e-16, -0.6) == 0.0);
  CHECK(current_to(-1e-16, 0.6) == 0.0);
  // Exactly north, with either sign of zero: 0, and not -0.
  for (const double zero : {0.0, -0.0}) {
    CAPTURE(std::signbit(zero));
    CHECK(wind_from(zero, -1.0) == 0.0);
    CHECK_FALSE(std::signbit(wind_from(zero, -1.0)));
    CHECK(current_to(zero, 1.0) == 0.0);
    CHECK_FALSE(std::signbit(current_to(zero, 1.0)));
    CHECK(wind_from(zero, 1.0) == 180.0);
    CHECK(current_to(zero, -1.0) == 180.0);
  }
  // A degree to each side of north: 359 and 1.
  const double u = std::tan(mov::core::detail::radians_per_degree);
  CHECK(near(wind_from(u, -1.0), 359.0));
  CHECK(near(wind_from(-u, -1.0), 1.0));
}

TEST_CASE("speeds are those of 3-4-5 triangles", "[core][vector_columns]") {
  const StationTable wind = derived("wind_u", "wind_v", {val(3.0), val(-6.0)},
                                    {val(-4.0), val(-8.0)});
  CHECK(column(wind, "wind_speed") == Column{val(5.0), val(10.0)});
  const StationTable current =
      derived("current_u", "current_v", {val(0.5)}, {val(-1.2)});
  CHECK(near(only(column(current, "current_speed")), 1.3));
}

TEST_CASE("calm: the speed is 0 and there is no direction",
          "[core][vector_columns]") {
  const Column u{val(0.0), val(-0.0), val(0.0)};
  const Column v{val(0.0), val(0.0), val(-1.0)};
  const StationTable wind = derived("wind_u", "wind_v", u, v);
  CHECK(column(wind, "wind_speed") == Column{val(0.0), val(0.0), val(1.0)});
  CHECK(column(wind, "wind_direction") ==
        Column{Missing{}, Missing{}, val(0.0)});
  const StationTable current = derived("current_u", "current_v", u, v);
  CHECK(column(current, "current_direction") ==
        Column{Missing{}, Missing{}, val(180.0)});
}

TEST_CASE("a component that is Missing or Dry leaves no speed or direction",
          "[core][vector_columns]") {
  // The other component is 0 at the end: neither calm nor north.
  const StationTable table =
      derived("current_u", "current_v",
              {Missing{}, val(1.0), Dry{}, val(1.0), Dry{}, Dry{}, val(0.0)},
              {val(1.0), Missing{}, val(1.0), Dry{}, Dry{}, Missing{}, Dry{}});
  const Column expected{Missing{}, Missing{}, Dry{}, Dry{},
                        Dry{},     Missing{}, Dry{}};
  CHECK(column(table, "current_speed") == expected);
  CHECK(column(table, "current_direction") == expected);
}

TEST_CASE("the new columns follow the table's own", "[core][vector_columns]") {
  const StationTable file = table_of(
      {{.token = "current_v", .unit = mps, .per_station = {{val(0.0)}}},
       {.token = "wind_u", .unit = mps, .per_station = {{val(3.0)}}},
       {.token = "water_level",
        .unit = Unit{mov::core::LengthUnit::meter},
        .per_station = {{val(9.0)}}},
       {.token = "wind_v", .unit = mps, .per_station = {{val(4.0)}}},
       {.token = "current_u", .unit = mps, .per_station = {{val(2.0)}}}});
  const StationTable table = with_speed_and_direction(file);
  CHECK(tokens(table) ==
        std::vector<std::string>{"current_v", "wind_u", "water_level", "wind_v",
                                 "current_u", "wind_speed", "wind_direction",
                                 "current_speed", "current_direction"});
  for (const std::size_t k :
       std::views::iota(std::size_t{0}, file.schema().size())) {
    CAPTURE(k);
    CHECK(table.series(StationIndex{0}, ColumnIndex{k}) ==
          file.series(StationIndex{0}, ColumnIndex{k}));
  }
  CHECK(only(column(table, "wind_speed")) == 5.0);
  CHECK(only(column(table, "current_speed")) == 2.0);
  CHECK(near(only(column(table, "current_direction")), 90.0));
}

TEST_CASE("the new columns are the quantities that gauges report",
          "[core][vector_columns]") {
  const auto meta = [](const StationTable& t,
                       std::size_t k) -> const SeriesMeta& {
    return t.schema()[k];
  };
  const StationTable wind =
      derived("wind_u", "wind_v", {val(1.0)}, {val(1.0)});
  REQUIRE(wind.schema().size() == 4);
  CHECK(meta(wind, 2) == SeriesMeta::make({.quantity = Quantity::wind_speed,
                                           .label = "Wind speed",
                                           .unit = mps}));
  CHECK(meta(wind, 3) ==
        SeriesMeta::make({.quantity = Quantity::wind_direction,
                          .label = "Wind direction (from)",
                          .unit = degree()}));
  const StationTable current =
      derived("current_u", "current_v", {val(1.0)}, {val(1.0)});
  REQUIRE(current.schema().size() == 4);
  CHECK(meta(current, 2) ==
        SeriesMeta::make(
            {.quantity = must(GenericQuantity::parse(
                 {.token = "current_speed",
                  .standard_name = "sea_water_speed"})),
             .label = "Current speed",
             .unit = mps}));
  CHECK(meta(current, 3) ==
        SeriesMeta::make(
            {.quantity = must(GenericQuantity::parse(
                 {.token = "current_direction",
                  .standard_name = "sea_water_velocity_to_direction"})),
             .label = "Current direction (to)",
             .unit = degree()}));
  // Neither is a height.
  CHECK_FALSE(mov::core::datum_applicable(meta(current, 2).quantity()));
  CHECK_FALSE(mov::core::datum_applicable(meta(current, 3).quantity()));
}

TEST_CASE("components along a grid give a speed and no direction",
          "[core][vector_columns]") {
  const StationTable wind =
      derived("x_wind", "y_wind", {val(3.0)}, {val(4.0)});
  CHECK(tokens(wind) ==
        std::vector<std::string>{"x_wind", "y_wind", "wind_speed"});
  CHECK(only(column(wind, "wind_speed")) == 5.0);
  const StationTable current = derived(
      "sea_water_x_velocity", "sea_water_y_velocity", {val(3.0)}, {val(4.0)});
  CHECK(tokens(current) ==
        std::vector<std::string>{"sea_water_x_velocity", "sea_water_y_velocity",
                                 "current_speed"});
  CHECK(only(column(current, "current_speed")) == 5.0);
}

TEST_CASE("a wind given both ways has the speed of east and north",
          "[core][vector_columns]") {
  const StationTable table = with_speed_and_direction(
      table_of({{.token = "x_wind", .unit = mps, .per_station = {{val(6.0)}}},
                {.token = "y_wind", .unit = mps, .per_station = {{val(8.0)}}},
                {.token = "wind_u", .unit = mps, .per_station = {{val(3.0)}}},
                {.token = "wind_v", .unit = mps, .per_station = {{val(4.0)}}}}));
  CHECK(tokens(table) ==
        std::vector<std::string>{"x_wind", "y_wind", "wind_u", "wind_v",
                                 "wind_speed", "wind_direction"});
  CHECK(only(column(table, "wind_speed")) == 5.0);
}

TEST_CASE("components in two units of speed", "[core][vector_columns]") {
  // 1 knot is 1852 m an hour: 3600 knots are 1852 m/s.
  const StationTable table = with_speed_and_direction(table_of(
      {{.token = "wind_u", .unit = mps, .per_station = {{val(-1852.0)}}},
       {.token = "wind_v",
        .unit = Unit{SpeedUnit::knot},
        .per_station = {{val(-3600.0)}}}}));
  CHECK(table.schema()[2].unit() == mps);
  CHECK(near(only(column(table, "wind_speed")), 1852.0 * std::sqrt(2.0)));
  CHECK(near(only(column(table, "wind_direction")), 45.0));
  // The component itself stays in knots.
  CHECK(table.schema()[1].unit() == Unit{SpeedUnit::knot});
  CHECK(only(column(table, "wind_v")) == -3600.0);
}

TEST_CASE("columns that are no speeds give nothing", "[core][vector_columns]") {
  const auto unchanged = [](std::string_view u, std::optional<Unit> u_unit,
                            std::string_view v, std::optional<Unit> v_unit) {
    const StationTable file = table_of({{.token = u,
                                         .unit = std::move(u_unit),
                                         .per_station = {{val(3.0)}}},
                                        {.token = v,
                                         .unit = std::move(v_unit),
                                         .per_station = {{val(4.0)}}}});
    return with_speed_and_direction(file) == file;
  };
  const auto stress = mov::core::parse_unit("m2 s-2");
  CHECK(unchanged("wind_stress_x", stress, "wind_stress_y", stress));
  CHECK(unchanged("wind_u", stress, "wind_v", stress));
  CHECK(unchanged("wind_u", mps, "wind_v", std::nullopt));
  CHECK(unchanged("wind_u", std::nullopt, "wind_v", mps));
  // Half a pair, and halves of two pairs.
  CHECK(unchanged("wind_u", mps, "wind_gust", mps));
  CHECK(unchanged("wind_v", mps, "wind_gust", mps));
  CHECK(unchanged("wind_u", mps, "current_v", mps));
  CHECK(unchanged("wind_u", mps, "y_wind", mps));
  CHECK(with_speed_and_direction(StationTable{}) == StationTable{});
}

TEST_CASE("a speed or direction of the file's own is kept",
          "[core][vector_columns]") {
  const StationTable table = with_speed_and_direction(table_of(
      {{.token = "wind_speed", .unit = mps, .per_station = {{val(7.0)}}},
       {.token = "wind_u", .unit = mps, .per_station = {{val(3.0)}}},
       {.token = "wind_v", .unit = mps, .per_station = {{val(4.0)}}}}));
  CHECK(tokens(table) == std::vector<std::string>{"wind_speed", "wind_u",
                                                  "wind_v", "wind_direction"});
  CHECK(only(column(table, "wind_speed")) == 7.0);
  // So a second time adds nothing.
  CHECK(with_speed_and_direction(table) == table);
}

TEST_CASE("each station has its own times and values",
          "[core][vector_columns]") {
  const std::array<double, 3> first_u{3.0, 0.0, 1.0};
  const std::array<double, 3> first_v{4.0, -2.0, 0.0};
  const StationTable table = with_speed_and_direction(table_of(
      {{.token = "wind_u",
        .unit = mps,
        .per_station = {values(first_u), Column{}, {val(-5.0)}}},
       {.token = "wind_v",
        .unit = mps,
        .per_station = {values(first_v), Column{}, {val(12.0)}}}}));
  CHECK(column(table, "wind_speed", 0) == Column{val(5.0), val(2.0), val(1.0)});
  CHECK(column(table, "wind_speed", 1).empty());
  CHECK(column(table, "wind_speed", 2) == Column{val(13.0)});
  CHECK(std::ranges::all_of(table.stations(), [&](StationIndex i) {
    return column(table, "wind_direction", i.value()).size() ==
           table.times(i).size();
  }));
}

TEST_CASE("the bearings agree with VectorSeries' cartesian direction",
          "[core][vector_columns]") {
  // Counter-clockwise from east, toward: the bearing toward is 90 less it.
  const auto turns = std::views::iota(-720, 720);
  const auto component = [&turns](auto f) {
    return mov::core::to_vector(
        turns | std::views::transform([f](int i) {
          const double angle =
              (i + 0.5) / 2.0 * mov::core::detail::radians_per_degree;
          return val(2.0 * f(angle));
        }));
  };
  const StationTable table =
      derived("current_u", "current_v",
              component([](double a) { return std::cos(a); }),
              component([](double a) { return std::sin(a); }));
  const auto pair = mov::core::vector_series(
      table, StationIndex{0}, ColumnIndex{0}, ColumnIndex{1});
  REQUIRE(pair.has_value());
  const auto cartesian = pair->cartesian_direction();
  const Column bearing = column(table, "current_direction");
  const auto agrees = [](Sample to, Sample angle) {
    const double b = must(to.value());
    return b >= 0.0 and b < 360.0 and
           std::abs(std::remainder(b - (90.0 - must(angle.value())), 360.0)) <
               1e-9;
  };
  CHECK(std::ranges::equal(bearing, cartesian.samples(), agrees));
  const auto speed = pair->magnitude();
  CHECK(std::ranges::equal(column(table, "current_speed"), speed.samples()));
}

TEST_CASE("a speed too large for a double is Missing",
          "[core][vector_columns]") {
  const StationTable table =
      derived("wind_u", "wind_v", {val(1.7e308)}, {val(1.7e308)});
  CHECK(column(table, "wind_speed") == Column{Missing{}});
  CHECK(near(only(column(table, "wind_direction")), 225.0));
}
