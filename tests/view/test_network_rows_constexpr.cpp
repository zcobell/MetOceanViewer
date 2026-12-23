// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Data tab's network rows and their switches
// (mov/view/network_rows.hpp).

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <optional>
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

/// The provider's place in network_table.
constexpr std::size_t index_of(DS s) {
  std::size_t i = 0;
  while (view::network_table[i].source != s) {
    ++i;
  }
  return i;
}

/// The catalog providers' sources, in for_each_catalog_provider's order.
constexpr std::array<DS, 3> visit_order() {
  std::array<DS, 3> out{};
  std::size_t i = 0;
  view::for_each_catalog_provider([&]<class P>() { out[i++] = P::source; });
  return out;
}

}  // namespace

TEST_CASE("each network's country and its rank among the country's",
          "[view][network]") {
  STATIC_REQUIRE(view::network_table[index_of(DS::noaa_coops)].country ==
                 view::Country{view::united_states});
  STATIC_REQUIRE(view::network_table[index_of(DS::usgs)].country ==
                 view::Country{view::united_states});
  STATIC_REQUIRE(view::network_table[index_of(DS::ndbc)].country ==
                 view::Country{view::united_states});
  // Today's order: CO-OPS, USGS, NDBC.
  STATIC_REQUIRE(view::network_table[index_of(DS::noaa_coops)].display_rank <
                 view::network_table[index_of(DS::usgs)].display_rank);
  STATIC_REQUIRE(view::network_table[index_of(DS::usgs)].display_rank <
                 view::network_table[index_of(DS::ndbc)].display_rank);
}

TEST_CASE("the catalog providers' places in network_table", "[view][network]") {
  STATIC_REQUIRE(view::network_of<core::provider::Coops> == 0);
  STATIC_REQUIRE(view::network_of<core::provider::Usgs> == 1);
  STATIC_REQUIRE(view::network_of<core::provider::Ndbc> == 2);
  STATIC_REQUIRE(visit_order() ==
                 std::array<DS, 3>{DS::noaa_coops, DS::usgs, DS::ndbc});
  STATIC_REQUIRE(view::network_label<core::provider::Usgs> == "USGS");
  STATIC_REQUIRE(view::network_index(DS::ndbc) == std::size_t{2});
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

TEST_CASE("a provider's types", "[view][network]") {
  STATIC_REQUIRE(view::types_of(DS::noaa_coops) ==
                 core::TypeSet{ST::coops_water_level, ST::coops_met,
                               ST::coops_air_gap, ST::coops_predictions});
  STATIC_REQUIRE(view::types_of(DS::usgs) == core::TypeSet{ST::usgs_stream});
  STATIC_REQUIRE(view::types_of(DS::ndbc) ==
                 core::TypeSet{ST::ndbc_buoy, ST::ndbc_fixed});
  STATIC_REQUIRE(view::types_of(DS::user).empty());
}

TEST_CASE("a switch turns types on or off", "[view][network]") {
  constexpr core::TypeSet shown = view::default_shown_types;
  STATIC_REQUIRE(
      view::with_types(shown, view::types_of(DS::noaa_coops), true) ==
      (shown | core::TypeSet{ST::coops_predictions}));
  STATIC_REQUIRE(view::with_types(shown, view::types_of(DS::ndbc), false) ==
                 core::TypeSet{ST::coops_water_level, ST::coops_met,
                               ST::coops_air_gap, ST::usgs_stream});
  // Off twice is off; on twice is on.
  STATIC_REQUIRE(
      view::with_types(shown, core::TypeSet{ST::usgs_stream}, true) == shown);
  STATIC_REQUIRE(
      view::with_types(core::TypeSet{}, core::TypeSet{ST::usgs_stream}, false)
          .empty());
}
