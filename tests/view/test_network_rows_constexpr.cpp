// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Data tab's network rows and their switches
// (mov/view/network_rows.hpp).

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string_view>

#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/view/network_rows.hpp"
#include "mov/view/type_visibility.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using ST = core::StationType;
using DS = core::DataSource;

/// The provider's network.
constexpr view::Network network(DS s) {
  return *std::ranges::find(view::every_network, s, &view::Network::source);
}

constexpr view::NetworkRow provider(DS s) {
  return {.network = network(s), .type = std::nullopt};
}
constexpr view::NetworkRow type(DS s, ST t) {
  return {.network = network(s), .type = t};
}

/// The catalog providers' sources, in for_each_catalog_provider's order.
constexpr std::array<DS, 3> visit_order() {
  std::array<DS, 3> out{};
  std::size_t i = 0;
  view::for_each_catalog_provider([&]<class P>() { out[i++] = P::source; });
  return out;
}

}  // namespace

TEST_CASE("each provider's row, then its types' rows", "[view][network]") {
  STATIC_REQUIRE(view::network_rows.size() == 10);
  STATIC_REQUIRE(view::network_rows[0] == provider(DS::noaa_coops));
  STATIC_REQUIRE(view::network_rows[1] ==
                 type(DS::noaa_coops, ST::coops_water_level));
  STATIC_REQUIRE(view::network_rows[2] == type(DS::noaa_coops, ST::coops_met));
  STATIC_REQUIRE(view::network_rows[3] ==
                 type(DS::noaa_coops, ST::coops_air_gap));
  STATIC_REQUIRE(view::network_rows[4] ==
                 type(DS::noaa_coops, ST::coops_predictions));
  STATIC_REQUIRE(view::network_rows[5] == provider(DS::usgs));
  STATIC_REQUIRE(view::network_rows[6] == type(DS::usgs, ST::usgs_stream));
  STATIC_REQUIRE(view::network_rows[7] == provider(DS::ndbc));
  STATIC_REQUIRE(view::network_rows[8] == type(DS::ndbc, ST::ndbc_buoy));
  STATIC_REQUIRE(view::network_rows[9] == type(DS::ndbc, ST::ndbc_fixed));
}

TEST_CASE("the catalog providers' places in network_table", "[view][network]") {
  STATIC_REQUIRE(view::network_of<core::provider::Coops>.index() == 0);
  STATIC_REQUIRE(view::network_of<core::provider::Usgs>.index() == 1);
  STATIC_REQUIRE(view::network_of<core::provider::Ndbc>.index() == 2);
  STATIC_REQUIRE(view::network_of<core::provider::Usgs>.source() == DS::usgs);
  STATIC_REQUIRE(view::every_network.size() == view::network_table.size());
  STATIC_REQUIRE(view::every_network[2] ==
                 view::network_of<core::provider::Ndbc>);
  STATIC_REQUIRE(visit_order() ==
                 std::array<DS, 3>{DS::noaa_coops, DS::usgs, DS::ndbc});
  STATIC_REQUIRE(view::network_label<core::provider::Usgs> == "USGS");
  STATIC_REQUIRE(provider(DS::usgs).source() == DS::usgs);
  STATIC_REQUIRE(type(DS::ndbc, ST::ndbc_buoy).source() == DS::ndbc);
  STATIC_REQUIRE(view::network_index(DS::ndbc) ==
                 view::network_of<core::provider::Ndbc>);
  STATIC_REQUIRE(not view::network_index(DS::user).has_value());
  STATIC_REQUIRE(not view::network_index(DS::harmonics).has_value());
}

TEST_CASE("every type is shown at the start but the prediction-only stations",
          "[view][network]") {
  STATIC_REQUIRE(not view::shown_by_default(ST::coops_predictions));
  STATIC_REQUIRE(view::shown_by_default(ST::coops_water_level));
  STATIC_REQUIRE(view::shown_by_default(ST::ndbc_fixed));
  STATIC_REQUIRE(view::default_shown_types ==
                 core::TypeSet{ST::coops_water_level, ST::coops_met,
                               ST::coops_air_gap, ST::usgs_stream,
                               ST::ndbc_buoy, ST::ndbc_fixed});
  STATIC_REQUIRE(view::view_of(ST::usgs_stream).type == ST::usgs_stream);
}

TEST_CASE("the rows' labels", "[view][network]") {
  using namespace std::string_view_literals;
  STATIC_REQUIRE(view::label(provider(DS::noaa_coops)) == "NOAA CO-OPS"sv);
  STATIC_REQUIRE(view::label(provider(DS::usgs)) == "USGS"sv);
  STATIC_REQUIRE(view::label(provider(DS::ndbc)) == "NDBC"sv);
  STATIC_REQUIRE(view::label(ST::coops_water_level) == "Water level"sv);
  STATIC_REQUIRE(view::label(ST::coops_met) == "Meteorological"sv);
  STATIC_REQUIRE(view::label(ST::coops_air_gap) == "Air gap"sv);
  STATIC_REQUIRE(view::label(ST::coops_predictions) == "Tide predictions"sv);
  STATIC_REQUIRE(view::label(ST::usgs_stream) == "Stream gauges"sv);
  STATIC_REQUIRE(view::label(ST::ndbc_buoy) == "Buoys"sv);
  STATIC_REQUIRE(view::label(ST::ndbc_fixed) == "Fixed stations"sv);
  STATIC_REQUIRE(view::label(type(DS::ndbc, ST::ndbc_buoy)) == "Buoys"sv);
}

TEST_CASE("a provider's types", "[view][network]") {
  STATIC_REQUIRE(view::types_of(DS::noaa_coops) ==
                 core::TypeSet{ST::coops_water_level, ST::coops_met,
                               ST::coops_air_gap, ST::coops_predictions});
  STATIC_REQUIRE(view::types_of(DS::usgs) == core::TypeSet{ST::usgs_stream});
  STATIC_REQUIRE(view::types_of(DS::ndbc) ==
                 core::TypeSet{ST::ndbc_buoy, ST::ndbc_fixed});
  STATIC_REQUIRE(view::types_of(DS::user).empty());
}

TEST_CASE("a provider's switch covers none, some or all of its types",
          "[view][network]") {
  constexpr core::TypeSet shown = view::default_shown_types;
  STATIC_REQUIRE(view::coverage(shown, DS::noaa_coops) == view::Coverage::some);
  STATIC_REQUIRE(view::coverage(shown, DS::usgs) == view::Coverage::all);
  STATIC_REQUIRE(view::coverage(shown, DS::ndbc) == view::Coverage::all);
  STATIC_REQUIRE(view::coverage(core::TypeSet{}, DS::ndbc) ==
                 view::Coverage::none);
  STATIC_REQUIRE(view::coverage(core::TypeSet{ST::ndbc_fixed}, DS::ndbc) ==
                 view::Coverage::some);
}

TEST_CASE("a switch turns its type, or its provider's types, on or off",
          "[view][network]") {
  constexpr core::TypeSet shown = view::default_shown_types;
  // A type row.
  STATIC_REQUIRE(
      view::with_row(shown, type(DS::noaa_coops, ST::coops_predictions),
                     true) == (shown | core::TypeSet{ST::coops_predictions}));
  STATIC_REQUIRE(
      view::with_row(shown, type(DS::noaa_coops, ST::coops_met), false) ==
      core::TypeSet{ST::coops_water_level, ST::coops_air_gap, ST::usgs_stream,
                    ST::ndbc_buoy, ST::ndbc_fixed});
  // Off twice is off; on twice is on.
  STATIC_REQUIRE(view::with_row(shown, type(DS::usgs, ST::usgs_stream), true) ==
                 shown);
  STATIC_REQUIRE(
      view::with_row(core::TypeSet{}, type(DS::usgs, ST::usgs_stream), false)
          .empty());
  // A provider row: all its types, and nobody else's.
  STATIC_REQUIRE(view::with_row(shown, provider(DS::noaa_coops), true) ==
                 (shown | core::TypeSet{ST::coops_predictions}));
  STATIC_REQUIRE(view::with_row(shown, provider(DS::noaa_coops), false) ==
                 core::TypeSet{ST::usgs_stream, ST::ndbc_buoy, ST::ndbc_fixed});
  STATIC_REQUIRE(view::with_types(shown, view::types_of(DS::ndbc), false) ==
                 core::TypeSet{ST::coops_water_level, ST::coops_met,
                               ST::coops_air_gap, ST::usgs_stream});
}

TEST_CASE("one value per network, indexed by network only", "[view][network]") {
  STATIC_REQUIRE([] {
    view::PerNetwork<int> counts;
    counts[view::network_of<core::provider::Usgs>] = 7;
    return counts[view::network_of<core::provider::Usgs>] == 7 and
           counts[view::network_of<core::provider::Coops>] == 0;
  }());
  // Each made from its network.
  constexpr view::PerNetwork<DS> sources{
      [](view::Network n) { return n.source(); }};
  STATIC_REQUIRE(sources[view::network_of<core::provider::Ndbc>] == DS::ndbc);
  STATIC_REQUIRE(std::ranges::equal(
      sources,
      view::network_table | std::views::transform(&view::NetworkInfo::source)));
}
