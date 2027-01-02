// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Data panel's network rows and the order networks are
// listed in (mov/view/network_table.hpp).

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string_view>

#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/view/country.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/type_visibility.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using ST = core::StationType;
using DS = core::DataSource;

constexpr view::CountryCode australia = *view::CountryCode::make("AU");
constexpr view::CountryCode canada = *view::CountryCode::make("CA");
constexpr view::CountryCode germany = *view::CountryCode::make("DE");
constexpr view::CountryCode norway = *view::CountryCode::make("NO");

/// The provider's network.
constexpr view::Network network(DS s) {
  return *std::ranges::find(view::every_network, s, &view::Network::source);
}

/// The catalog providers' sources, in for_each_catalog_provider's order.
constexpr std::array<DS, 3> visit_order() {
  std::array<DS, 3> out{};
  std::size_t i = 0;
  view::for_each_catalog_provider([&]<class P>() { out[i++] = P::source; });
  return out;
}

/// The same, in for_each_listed_provider's.
constexpr std::array<DS, 3> listed_order_of_providers() {
  std::array<DS, 3> out{};
  std::size_t i = 0;
  view::for_each_listed_provider([&]<class P>() { out[i++] = P::source; });
  return out;
}

}  // namespace

TEST_CASE("each network's country and its rank among the country's",
          "[view][network]") {
  STATIC_REQUIRE(network(DS::noaa_coops).info().country ==
                 view::Country{view::united_states});
  STATIC_REQUIRE(network(DS::usgs).info().country ==
                 view::Country{view::united_states});
  STATIC_REQUIRE(network(DS::ndbc).info().country ==
                 view::Country{view::united_states});
  // Today's order: CO-OPS, USGS, NDBC.
  STATIC_REQUIRE(network(DS::noaa_coops).info().display_rank <
                 network(DS::usgs).info().display_rank);
  STATIC_REQUIRE(network(DS::usgs).info().display_rank <
                 network(DS::ndbc).info().display_rank);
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
  STATIC_REQUIRE(view::network_label<core::provider::Coops> == "NOAA CO-OPS"sv);
  STATIC_REQUIRE(view::network_label<core::provider::Ndbc> == "NDBC"sv);
  STATIC_REQUIRE(view::label(ST::coops_water_level) == "Water level"sv);
  STATIC_REQUIRE(view::label(ST::coops_met) == "Meteorological"sv);
  STATIC_REQUIRE(view::label(ST::coops_air_gap) == "Air gap"sv);
  STATIC_REQUIRE(view::label(ST::coops_predictions) == "Tide predictions"sv);
  STATIC_REQUIRE(view::label(ST::usgs_stream) == "Stream gauges"sv);
  STATIC_REQUIRE(view::label(ST::ndbc_buoy) == "Buoys"sv);
  STATIC_REQUIRE(view::label(ST::ndbc_fixed) == "Fixed stations"sv);
}

TEST_CASE(
    "networks are listed by region, country, then rank, whatever the table's "
    "order",
    "[view][network]") {
  using Table = std::array<view::NetworkInfo, 8>;
  constexpr Table table{view::NetworkInfo{.source = DS::usgs,
                                          .label = "global",
                                          .country = view::International{},
                                          .display_rank = 0},
                        view::NetworkInfo{.source = DS::usgs,
                                          .label = "us second",
                                          .country = view::united_states,
                                          .display_rank = 1},
                        view::NetworkInfo{.source = DS::usgs,
                                          .label = "norway",
                                          .country = norway,
                                          .display_rank = 0},
                        view::NetworkInfo{.source = DS::usgs,
                                          .label = "germany second",
                                          .country = germany,
                                          .display_rank = 7},
                        view::NetworkInfo{.source = DS::usgs,
                                          .label = "us first",
                                          .country = view::united_states,
                                          .display_rank = 0},
                        view::NetworkInfo{.source = DS::usgs,
                                          .label = "germany first",
                                          .country = germany,
                                          .display_rank = 2},
                        view::NetworkInfo{.source = DS::usgs,
                                          .label = "australia",
                                          .country = australia,
                                          .display_rank = 0},
                        view::NetworkInfo{.source = DS::usgs,
                                          .label = "canada",
                                          .country = canada,
                                          .display_rank = 0}};
  STATIC_REQUIRE(view::listed_order(table) ==
                 std::array<std::size_t, 8>{6, 5, 3, 2, 7, 4, 1, 0});
  // Today's: CO-OPS, USGS, NDBC.
  STATIC_REQUIRE(view::display_order ==
                 std::array{view::network_of<core::provider::Coops>,
                            view::network_of<core::provider::Usgs>,
                            view::network_of<core::provider::Ndbc>});
  STATIC_REQUIRE(listed_order_of_providers() ==
                 std::array<DS, 3>{DS::noaa_coops, DS::usgs, DS::ndbc});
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
