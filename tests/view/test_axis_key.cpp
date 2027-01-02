// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Which series share a value axis (mov/view/axis_key.hpp;
// docs/chart-design.md section 5.6, decision 88), that the rule agrees with
// what io::assemble refuses, and the panes made from it.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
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
using mov::test::must;
using view::AxisGroup;
using view::AxisKey;

/// Stations of one file.
view::StationRef station(std::uint32_t i) {
  return view::ProjectStationRef{.layer = view::LayerId{1}, .station = i};
}
/// The first station of another file.
view::StationRef other_file() {
  return view::ProjectStationRef{.layer = view::LayerId{2}, .station = 0};
}
view::StationRef gauge(std::string_view id) {
  return view::CatalogRef<core::provider::Coops>{
      .id = core::StationId<core::provider::Coops>::make(id).value()};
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
enum class Shares : std::uint8_t {
  never,
  within_a_station,
  /// Any two stations of one file; a network's within the station only.
  within_a_file,
  across_stations
};

Shares sharing(const core::SeriesMeta& a, const core::SeriesMeta& b) {
  const auto share = [&](const view::StationRef& of_a,
                         const view::StationRef& of_b) {
    return view::axis_key(a, of_a, std::nullopt) ==
           view::axis_key(b, of_b, std::nullopt);
  };
  const bool station_alone = share(station(0), station(0));
  const bool file = share(station(0), station(1));
  const bool any = share(station(0), other_file());
  // Each implies the one before it.
  CHECK((station_alone or not file));
  CHECK((file or not any));
  // A network's stations are as those of files of their own.
  CHECK(share(gauge("8761724"), gauge("8761724")) == station_alone);
  CHECK(share(gauge("8761724"), gauge("8729840")) == any);
  CHECK(share(gauge("8761724"), station(0)) == any);
  if (any) {
    return Shares::across_stations;
  }
  if (file) {
    return Shares::within_a_file;
  }
  return station_alone ? Shares::within_a_station : Shares::never;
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
      {.name = "chart datum",
       .a = level(VerticalDatum::cd),
       .b = level(VerticalDatum::cd),
       .expected = within_a_station},
      {.name = "a station datum and chart datum",
       .a = level(VerticalDatum::stnd),
       .b = level(VerticalDatum::cd),
       .expected = never},
      {.name = "an unset datum",
       .a = level(std::nullopt),
       .b = level(std::nullopt),
       .expected = within_a_file},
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
       .expected = within_a_file},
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
       .a = meta(generic("usgs_63160"), LengthUnit::foot),
       .b = meta(generic("usgs_63160"), LengthUnit::foot),
       .expected = within_a_file},
      {.name = "a USGS parameter that has no datum",
       .a = meta(generic("usgs_63680"), unit("FNU")),
       .b = meta(generic("usgs_63680"), unit("FNU")),
       .expected = across_stations},
      {.name = "two generic quantities",
       .a = meta(generic("usgs_63680"), unit("FNU")),
       .b = meta(generic("usgs_00300"), unit("FNU")),
       .expected = never},
      {.name = "one generic token, two standard names",
       .a = meta(generic("x", "a"), LengthUnit::meter, VerticalDatum::msl),
       .b = meta(generic("x", "b"), LengthUnit::meter, VerticalDatum::msl),
       .expected = never},
      {.name = "the unknown quantity on one datum",
       .a = meta(core::GenericQuantity::value(), LengthUnit::meter,
                 VerticalDatum::msl),
       .b = meta(core::GenericQuantity::value(), LengthUnit::meter,
                 VerticalDatum::msl),
       .expected = across_stations},
      {.name = "the unknown quantity, unit and datum unset",
       .a = meta(core::GenericQuantity::value(), std::nullopt),
       .b = meta(core::GenericQuantity::value(), std::nullopt),
       .expected = within_a_file},
  };
}

/// Why io::assemble refuses two series as one variable of two stations.
enum class Conflict : std::uint8_t { none, quantity, datum, unit };

Conflict conflict_in_a_table(const core::SeriesMeta& a,
                             const core::SeriesMeta& b) {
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
  if (table) {
    return Conflict::none;
  }
  return std::visit(
      core::Overloaded{
          [](const io::QuantityConflict&) { return Conflict::quantity; },
          [](const io::DatumConflict&) { return Conflict::datum; },
          [](const io::UnitConflict&) { return Conflict::unit; },
          [](const core::TableError&) { return Conflict::none; },
          [](const io::DuplicateQuantity&) { return Conflict::none; }},
      table.error());
}

AxisKey water_key(std::uint32_t owner = 0) {
  return view::axis_key(level(VerticalDatum::mllw), station(owner),
                        std::nullopt);
}
AxisKey wind_key(std::uint32_t owner = 0) {
  return view::axis_key(
      meta(Quantity::wind_speed, core::SpeedUnit::meter_per_second),
      station(owner), std::nullopt);
}
AxisKey gage_key(std::uint32_t owner) {
  return view::axis_key(level(VerticalDatum::stnd), station(owner),
                        std::nullopt);
}

/// Every sequence of at most `longest` elements of `pool`, the empty one
/// first.
template <class T>
std::vector<std::vector<T>> sequences(const std::vector<T>& pool,
                                      std::size_t longest) {
  std::vector<std::vector<T>> all{{}};
  std::size_t first = 0;  // of the sequences of the length just made
  for (std::size_t length = 0; length < longest; ++length) {
    const std::size_t last = all.size();
    for (std::size_t i = first; i < last; ++i) {
      for (const T& element : pool) {
        std::vector<T> longer = all[i];
        longer.push_back(element);
        all.push_back(std::move(longer));
      }
    }
    first = last;
  }
  return all;
}

/// Every index below n is in exactly one group; a group is not empty and its
/// indices increase.
bool partitions(const std::vector<AxisGroup>& groups, std::size_t n) {
  std::vector<std::size_t> all;
  for (const AxisGroup& g : groups) {
    if (g.series.empty() or not std::ranges::is_sorted(g.series)) {
      return false;
    }
    all.insert(all.end(), g.series.begin(), g.series.end());
  }
  std::ranges::sort(all);
  return std::ranges::equal(all, std::views::iota(std::size_t{0}, n));
}

std::size_t first_of(const AxisGroup& g) { return g.series.front(); }

/// The laws of axis_groups: a partition into one group per distinct key, in
/// the order the keys first appear.
bool is_the_group_by(const std::vector<AxisGroup>& groups,
                     const std::vector<AxisKey>& keys) {
  return partitions(groups, keys.size()) and
         std::ranges::all_of(
             groups,
             [&](const AxisGroup& g) {
               return std::ranges::all_of(
                          g.series,
                          [&](std::size_t i) { return keys[i] == g.key; }) and
                      std::ranges::count(groups, g.key, &AxisGroup::key) == 1;
             }) and
         std::ranges::is_sorted(groups, {}, first_of);
}

/// The laws of member_panes: a partition into one pane per distinct member
/// and key, ordered by the member's first series and then by the pane's.
bool are_the_member_panes(const std::vector<AxisGroup>& panes,
                          const std::vector<view::MemberAxis>& series) {
  const auto place = [&](const AxisGroup& pane) {
    const auto member =
        std::ranges::find_if(series, [&](const view::MemberAxis& s) {
          return s.member() == series[first_of(pane)].member();
        });
    return std::pair{member - series.begin(), first_of(pane)};
  };
  return partitions(panes, series.size()) and
         std::ranges::all_of(
             panes,
             [&](const AxisGroup& pane) {
               const view::MemberAxis& first = series[first_of(pane)];
               return pane.key == first.key() and
                      std::ranges::all_of(
                          pane.series,
                          [&](std::size_t i) { return series[i] == first; }) and
                      std::ranges::count_if(panes, [&](const AxisGroup& other) {
                        return series[first_of(other)] == first;
                      }) == 1;
             }) and
         std::ranges::is_sorted(panes, {}, place);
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
  std::vector<core::SeriesMeta> metas;
  for (const Case& c : cases()) {
    metas.push_back(c.a);
    metas.push_back(c.b);
  }
  std::vector<Conflict> seen;
  for (const core::SeriesMeta& a : metas) {
    for (const core::SeriesMeta& b : metas) {
      seen.push_back(conflict_in_a_table(a, b));
      if (seen.back() != Conflict::none) {
        CAPTURE(core::token(a.quantity()), core::token(b.quantity()));
        CHECK(sharing(a, b) == Shares::never);
      }
    }
  }
  CHECK(std::ranges::contains(seen, Conflict::quantity));
  CHECK(std::ranges::contains(seen, Conflict::datum));
  CHECK(std::ranges::contains(seen, Conflict::unit));
}

TEST_CASE("axis_key holds what a pane's title names", "[view][axis_key]") {
  STATIC_REQUIRE_FALSE(std::is_aggregate_v<AxisKey>);
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<AxisKey>);

  const AxisKey predicted =
      view::axis_key(meta(Quantity::water_level_prediction, LengthUnit::foot,
                          VerticalDatum::mllw),
                     station(0), std::nullopt);
  CHECK(predicted.quantity() == core::QuantityId{Quantity::water_level});
  CHECK(predicted.unit() == view::AxisUnit{core::Unit{LengthUnit::foot}});
  CHECK(predicted.datum() ==
        view::AxisDatum{view::CommonDatum{.datum = VerticalDatum::mllw}});

  const AxisKey gage = gage_key(3);
  CHECK(gage.datum() ==
        view::AxisDatum{view::StationDatum{.datum = VerticalDatum::stnd,
                                           .station = station(3),
                                           .surface = std::nullopt}});
  const AxisKey unset = view::axis_key({}, station(4), std::nullopt);
  const view::AxisSource file{view::LayerId{1}};
  CHECK(unset.datum() == view::AxisDatum{view::UnsetDatum{.source = file}});
  CHECK(unset.unit() == view::AxisUnit{view::UnsetUnit{.source = file}});
  const view::AxisSource network{
      std::get<view::CatalogRef<core::provider::Coops>>(gauge("8761724"))};
  const AxisKey of_a_gauge = view::axis_key({}, gauge("8761724"), std::nullopt);
  CHECK(of_a_gauge.unit() ==
        view::AxisUnit{view::UnsetUnit{.source = network}});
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

TEST_CASE("axis_groups keeps its laws over every short sequence of keys",
          "[view][axis_key]") {
  const std::vector<AxisKey> pool{water_key(), wind_key(), gage_key(0),
                                  gage_key(1)};
  CHECK(std::ranges::all_of(
      sequences(pool, 5), [](const std::vector<AxisKey>& keys) {
        return is_the_group_by(view::axis_groups(keys), keys);
      }));
}

TEST_CASE("member_panes: a pane per member, split where an axis must be",
          "[view][axis_key]") {
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<view::MemberAxis>);
  CHECK(view::member_panes({}).empty());

  const core::SeriesMeta water = level(VerticalDatum::mllw);
  const core::SeriesMeta wind =
      meta(Quantity::wind_speed, core::SpeedUnit::meter_per_second);
  const view::MemberAxis gage{level(VerticalDatum::stnd), station(3),
                              std::nullopt};
  CHECK(gage.member() == station(3));
  CHECK(gage.key() == gage_key(3));

  // One series each: a pane each, though the axes are equal.
  const std::vector<view::MemberAxis> single{{water, station(2), std::nullopt},
                                             {water, station(0), std::nullopt}};
  CHECK(view::member_panes(single) ==
        std::vector<AxisGroup>{{.key = water_key(), .series = {0}},
                               {.key = water_key(), .series = {1}}});

  // Interleaved: member 0's two water levels share a pane, and its wind's
  // comes next, before member 1's.
  const std::vector<view::MemberAxis> several{
      {water, station(0), std::nullopt},
      {water, station(1), std::nullopt},
      {wind, station(0), std::nullopt},
      {water, station(0), std::nullopt}};
  CHECK(view::member_panes(several) ==
        std::vector<AxisGroup>{{.key = water_key(), .series = {0, 3}},
                               {.key = wind_key(), .series = {2}},
                               {.key = water_key(), .series = {1}}});

  const std::vector<view::MemberAxis> pool{{water, station(0), std::nullopt},
                                           {wind, station(0), std::nullopt},
                                           {water, station(1), std::nullopt},
                                           {wind, station(1), std::nullopt}};
  CHECK(std::ranges::all_of(
      sequences(pool, 5), [](const std::vector<view::MemberAxis>& series) {
        return are_the_member_panes(view::member_panes(series), series);
      }));
}

TEST_CASE(
    "shown_groups drops the panes with no shown series and keeps the "
    "content's indices",
    "[view][axis_key]") {
  // Observed, predicted, residual.
  const std::vector<AxisGroup> panes = view::axis_groups(std::vector<AxisKey>{
      water_key(), water_key(),
      view::axis_key(meta(Quantity::difference, LengthUnit::meter), station(0),
                     std::nullopt)});
  REQUIRE(panes.size() == 2);

  CHECK(view::shown_groups(panes, {true, true, true}) == panes);
  // Observed hidden: its pane stays for predicted, and index 1 still names
  // predicted, not the first series shown.
  CHECK(view::shown_groups(panes, {false, true, true}) == panes);
  CHECK(view::shown_groups(panes, {true, true, false}) ==
        std::vector<AxisGroup>{panes[0]});
  CHECK(view::shown_groups(panes, {false, false, true}) ==
        std::vector<AxisGroup>{panes[1]});
  CHECK(view::shown_groups(panes, {false, false, false}).empty());
  CHECK(view::shown_groups({}, {}).empty());
}

TEST_CASE("two zeros of one station are two axes", "[view][axis_key]") {
  namespace cg = core::gauge;
  const auto zero = [](double msl) {
    return must(cg::Zero::make(
        VerticalDatum::stnd,
        {{.since = std::nullopt,
          .table = must(core::DatumTable::from_heights(
              VerticalDatum::stnd,
              std::array{core::DatumHeight{
                  .datum = VerticalDatum::msl,
                  .height = core::Length::in(msl, LengthUnit::meter)}}))}}));
  };
  // As whoever shows the series makes it: the surface of the datum shown.
  const auto key = [](std::string_view series, const cg::Zero& from,
                      VerticalDatum shown) {
    return view::axis_key(
        level(shown), station(0),
        cg::surface_of(must(cg::SeriesKey::make(std::string{series})), from,
                       shown));
  };
  const cg::Zero upstream = zero(1.0);
  const cg::Zero downstream = zero(2.0);
  CHECK(key("stage", upstream, VerticalDatum::stnd) !=
        key("downstream", downstream, VerticalDatum::stnd));
  CHECK(key("stage", upstream, VerticalDatum::stnd) ==
        key("predicted", upstream, VerticalDatum::stnd));
  // On another datum they are comparable, wherever they were measured from;
  // on the chart datum of their station too.
  for (const VerticalDatum shown : {VerticalDatum::msl, VerticalDatum::cd}) {
    CHECK(key("stage", upstream, shown) ==
          key("downstream", downstream, shown));
  }
  // Two that say nothing of their heights are not known to be one.
  const cg::Zero unknown = cg::Zero::unknown(VerticalDatum::stnd);
  CHECK(key("stage", unknown, VerticalDatum::stnd) !=
        key("downstream", unknown, VerticalDatum::stnd));
}
