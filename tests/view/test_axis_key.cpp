// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Which series share a value axis (mov/view/axis_key.hpp;
// docs/chart-design.md section 5.6, decision 88), that the rule agrees with
// what io::assemble refuses, and the panes made from it.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/io/series_table.hpp"
#include "mov/test/must.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;
using core::LengthUnit;
using core::Quantity;
using core::VerticalDatum;
using view::AxisGroup;
using view::AxisKey;

/// Two stations; the key uses a StationRef's identity only, so which
/// network they are of does not matter.
view::StationRef station(std::uint32_t i) {
  return view::ProjectStationRef{.layer = view::LayerId{1}, .station = i};
}

core::QuantityId generic(std::string_view token,
                         std::string_view standard_name = "") {
  return mov::test::must(core::GenericQuantity::parse(
      {.token = token, .standard_name = standard_name}));
}

core::Unit unit(std::string_view text) {
  return mov::test::must(core::parse_unit(text));
}

core::SeriesMeta meta(core::QuantityId quantity, std::optional<core::Unit> u,
                      std::optional<VerticalDatum> datum = std::nullopt) {
  const core::SeriesMeta made = core::SeriesMeta::make(
      {.quantity = std::move(quantity), .label = {}, .unit = std::move(u)});
  return datum ? made.assume_datum(*datum).value() : made;
}

core::SeriesMeta level(std::optional<VerticalDatum> datum) {
  return meta(Quantity::water_level, LengthUnit::meter, datum);
}

/// Which stations' series of two metadatas share an axis.
enum class Shares : std::uint8_t { never, within_a_station, across_stations };

Shares sharing(const core::SeriesMeta& a, const core::SeriesMeta& b) {
  const AxisKey key = view::axis_key(a, station(0));
  const bool within = key == view::axis_key(b, station(0));
  const bool across = key == view::axis_key(b, station(1));
  CHECK((within or not across));  // across stations implies within one
  if (across) {
    return Shares::across_stations;
  }
  return within ? Shares::within_a_station : Shares::never;
}

struct Case {
  std::string_view name;
  core::SeriesMeta a;
  core::SeriesMeta b;
  Shares expected;
};

std::vector<Case> cases() {
  using enum Shares;
  const core::Unit speed = core::SpeedUnit::meter_per_second;
  const core::Unit degree = core::degree();
  return {
      {.name = "observed and predicted on one datum",
       .a = level(VerticalDatum::mllw),
       .b = meta(Quantity::water_level_prediction, LengthUnit::meter,
                 VerticalDatum::mllw),
       .expected = across_stations},
      {.name = "observed and predicted on two datums",
       .a = level(VerticalDatum::navd88),
       .b = meta(Quantity::water_level_prediction, LengthUnit::meter,
                 VerticalDatum::mllw),
       .expected = never},
      {.name = "one datum",
       .a = level(VerticalDatum::navd88),
       .b = level(VerticalDatum::navd88),
       .expected = across_stations},
      {.name = "two datums",
       .a = level(VerticalDatum::navd88),
       .b = level(VerticalDatum::ngvd29),
       .expected = never},
      {.name = "a station datum",
       .a = level(VerticalDatum::stnd),
       .b = level(VerticalDatum::stnd),
       .expected = within_a_station},
      {.name = "an unset datum",
       .a = level(std::nullopt),
       .b = level(std::nullopt),
       .expected = within_a_station},
      {.name = "a station datum and an unset one",
       .a = level(VerticalDatum::stnd),
       .b = level(std::nullopt),
       .expected = never},
      {.name = "a datum and an unset one",
       .a = level(VerticalDatum::mllw),
       .b = level(std::nullopt),
       .expected = never},
      {.name = "two units of one family",
       .a = level(VerticalDatum::mllw),
       .b = meta(Quantity::water_level, LengthUnit::foot, VerticalDatum::mllw),
       .expected = never},
      {.name = "an unset unit",
       .a = meta(Quantity::discharge, std::nullopt),
       .b = meta(Quantity::discharge, std::nullopt),
       .expected = within_a_station},
      {.name = "a unit and an unset one",
       .a = meta(Quantity::wind_speed, speed),
       .b = meta(Quantity::wind_speed, std::nullopt),
       .expected = never},
      {.name = "wind speed and gust",
       .a = meta(Quantity::wind_speed, speed),
       .b = meta(Quantity::wind_gust, speed),
       .expected = across_stations},
      {.name = "wind speed and its component",
       .a = meta(Quantity::wind_speed, speed),
       .b = meta(Quantity::wind_u, speed),
       .expected = never},
      {.name = "wind speed and direction",
       .a = meta(Quantity::wind_speed, speed),
       .b = meta(Quantity::wind_direction, degree),
       .expected = never},
      {.name = "residuals",
       .a = meta(Quantity::difference, LengthUnit::meter),
       .b = meta(Quantity::difference, LengthUnit::meter),
       .expected = across_stations},
      {.name = "a residual and its water level",
       .a = meta(Quantity::difference, LengthUnit::meter),
       .b = level(std::nullopt),
       .expected = never},
      {.name = "a generic quantity on one datum",
       .a = meta(generic("level"), LengthUnit::meter, VerticalDatum::navd88),
       .b = meta(generic("level"), LengthUnit::meter, VerticalDatum::navd88),
       .expected = across_stations},
      {.name = "a generic quantity, which may need a datum",
       .a = meta(generic("usgs_63680"), unit("FNU")),
       .b = meta(generic("usgs_63680"), unit("FNU")),
       .expected = within_a_station},
      {.name = "two generic quantities",
       .a = meta(generic("usgs_63680"), unit("FNU")),
       .b = meta(generic("usgs_00300"), unit("FNU")),
       .expected = never},
      {.name = "one generic token, two standard names",
       .a = meta(generic("x", "a"), LengthUnit::meter, VerticalDatum::msl),
       .b = meta(generic("x", "b"), LengthUnit::meter, VerticalDatum::msl),
       .expected = never},
      {.name = "the unknown quantity",
       .a = meta(core::GenericQuantity::value(), std::nullopt),
       .b = meta(core::GenericQuantity::value(), std::nullopt),
       .expected = within_a_station},
  };
}

/// Whether io::assemble refuses the two as one variable of two stations.
bool conflict_in_a_table(const core::SeriesMeta& a, const core::SeriesMeta& b) {
  const auto columns = [](std::string id, const core::SeriesMeta& m) {
    return io::StationColumns{
        .station =
            {.id = core::StationKey::make(std::move(id)).value(),
             .name = {},
             .location =
                 core::Location::make({.lat = 30.0, .lon = -88.0}).value(),
             .native = std::nullopt,
             .source = std::nullopt},
        .columns = {
            core::TimeSeries::make({core::Time{std::chrono::milliseconds{0}}},
                                   {core::Sample::of(1.0).value()}, m)
                .value()}};
  };
  const auto table = io::assemble({columns("a", a), columns("b", b)});
  return not table and
         (std::holds_alternative<io::QuantityConflict>(table.error()) or
          std::holds_alternative<io::DatumConflict>(table.error()) or
          std::holds_alternative<io::UnitConflict>(table.error()));
}

AxisKey water_key(std::uint32_t owner = 0) {
  return view::axis_key(level(VerticalDatum::mllw), station(owner));
}
AxisKey wind_key(std::uint32_t owner = 0) {
  return view::axis_key(
      meta(Quantity::wind_speed, core::SpeedUnit::meter_per_second),
      station(owner));
}
AxisKey gage_key(std::uint32_t owner) {
  return view::axis_key(level(VerticalDatum::stnd), station(owner));
}

}  // namespace

TEST_CASE("axis_key: which series share an axis", "[view][axis_key]") {
  for (const Case& c : cases()) {
    CAPTURE(c.name);
    CHECK(sharing(c.a, c.b) == c.expected);
    CHECK(sharing(c.b, c.a) == c.expected);
  }
}

TEST_CASE("axis_key: what an export's table refuses never shares an axis",
          "[view][axis_key]") {
  const std::vector<Case> all = cases();
  std::size_t conflicts = 0;
  for (const Case& a : all) {
    for (const Case& b : all) {
      if (conflict_in_a_table(a.a, b.b)) {
        CAPTURE(a.name, b.name);
        CHECK(sharing(a.a, b.b) == Shares::never);
        ++conflicts;
      }
    }
  }
  CHECK(conflicts > 0);
}

TEST_CASE("axis_key holds what a pane's title names", "[view][axis_key]") {
  STATIC_REQUIRE_FALSE(std::is_aggregate_v<AxisKey>);
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<AxisKey>);

  const AxisKey predicted =
      view::axis_key(meta(Quantity::water_level_prediction, LengthUnit::foot,
                          VerticalDatum::mllw),
                     station(0));
  CHECK(predicted.quantity() == core::QuantityId{Quantity::water_level});
  CHECK(predicted.unit() == view::AxisUnit{core::Unit{LengthUnit::foot}});
  CHECK(predicted.datum() ==
        view::AxisDatum{view::CommonDatum{.datum = VerticalDatum::mllw}});

  const AxisKey gage = gage_key(3);
  CHECK(gage.datum() ==
        view::AxisDatum{view::StationDatum{.station = station(3)}});
  const AxisKey unset = view::axis_key({}, station(4));
  CHECK(unset.datum() ==
        view::AxisDatum{view::UnsetDatum{.station = station(4)}});
  CHECK(unset.unit() == view::AxisUnit{view::UnsetUnit{.station = station(4)}});
  const AxisKey wind = wind_key();
  CHECK(wind.datum() == view::AxisDatum{view::NoDatum{}});
}

TEST_CASE("axis_groups is a stable group-by in order of first appearance",
          "[view][axis_key]") {
  CHECK(view::axis_groups({}).empty());

  // Wind first; the gage heights of two stations apart; the common datum of
  // two stations together.
  const std::vector<AxisKey> keys{wind_key(0), water_key(0), gage_key(0),
                                  wind_key(1), gage_key(1),  water_key(1),
                                  gage_key(0)};
  const std::vector<AxisGroup> expected{
      {.key = wind_key(), .series = {0, 3}},
      {.key = water_key(), .series = {1, 5}},
      {.key = gage_key(0), .series = {2, 6}},
      {.key = gage_key(1), .series = {4}},
  };
  CHECK(view::axis_groups(keys) == expected);
}

TEST_CASE("member_panes: a pane per member, split where an axis must be",
          "[view][axis_key]") {
  CHECK(view::member_panes({}).empty());

  const auto of = [](std::uint32_t member, AxisKey key) {
    return view::MemberSeries{.member = station(member), .key = std::move(key)};
  };
  // One series each: a pane each, though the axes are equal.
  const std::vector<view::MemberSeries> single{of(2, water_key()),
                                               of(0, water_key())};
  CHECK(view::member_panes(single) ==
        std::vector<AxisGroup>{{.key = water_key(), .series = {0}},
                               {.key = water_key(), .series = {1}}});

  // Several: member 0's two water levels share a pane, its wind has another.
  const std::vector<view::MemberSeries> several{
      of(0, water_key()), of(1, water_key()), of(0, wind_key()),
      of(0, water_key())};
  CHECK(view::member_panes(several) ==
        std::vector<AxisGroup>{{.key = water_key(), .series = {0, 3}},
                               {.key = water_key(), .series = {1}},
                               {.key = wind_key(), .series = {2}}});
}
