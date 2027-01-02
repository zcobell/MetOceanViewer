// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The keys of the on/off lists the settings remember: the Data panel's groups
// (mov/view/group_states.hpp) and the station types' switches
// (mov/view/type_states.hpp); and the filter's word rule
// (mov/view/word_match.hpp).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <string_view>

#include "mov/core/station.hpp"
#include "mov/view/country.hpp"
#include "mov/view/group_states.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/state_key.hpp"
#include "mov/view/type_states.hpp"
#include "mov/view/word_match.hpp"

namespace view = mov::view;

namespace {

/// A row's folded path.
constexpr std::string_view path = "united states noaa co-ops tide predictions";

}  // namespace

TEST_CASE("group keys: this version's, and any version's",
          "[view][network_tree]") {
  STATIC_REQUIRE(view::group_key(view::Region::north_america) ==
                 "region:north_america");
  STATIC_REQUIRE(view::group_key(view::Region::australia_new_zealand) ==
                 "region:australia_new_zealand");
  STATIC_REQUIRE(view::network_group_key("noaa_coops") == "network:noaa_coops");
  // Every key this version makes can be saved.
  STATIC_REQUIRE(
      std::ranges::all_of(view::every_region, [](view::Region region) {
        return view::is_group_key(view::group_key(region));
      }));
  STATIC_REQUIRE(std::ranges::all_of(
      view::network_table, [](const view::NetworkInfo& row) {
        // A copy: with -fsanitize=undefined GCC 14 takes no address inside
        // the table as constant.
        const view::Country country = row.country;
        const auto region = view::region_of(country);
        return region.has_value() and
               view::is_group_key(view::group_key(*region)) and
               view::is_group_key(
                   view::network_group_key(mov::core::to_token(row.source)));
      }));
  // A later version's kind of group, or token.
  STATIC_REQUIRE(view::is_group_key("basin:north-sea"));
  STATIC_REQUIRE(view::is_group_key("network:uk.ea-2"));
  STATIC_REQUIRE(not view::is_group_key("region:"));
  STATIC_REQUIRE(not view::is_group_key(":europe"));
  STATIC_REQUIRE(not view::is_group_key("Region:europe"));
  STATIC_REQUIRE(not view::is_group_key("region:eu rope"));
  STATIC_REQUIRE(not view::is_group_key("region:europe:x"));
  STATIC_REQUIRE(not view::is_group_key("usgs"));
  STATIC_REQUIRE(not view::is_group_key(""));
  STATIC_REQUIRE(not view::is_group_key("network:" +
                                        std::string(view::max_state_key, 'a')));
}

TEST_CASE("a station type's key", "[view][network_tree]") {
  STATIC_REQUIRE(view::is_type_key("ndbc.fixed"));
  STATIC_REQUIRE(view::is_type_key("uk-ea.tide_gauge"));
  STATIC_REQUIRE(not view::is_type_key("fixed"));
  STATIC_REQUIRE(not view::is_type_key("ndbc."));
  STATIC_REQUIRE(not view::is_type_key(".fixed"));
  STATIC_REQUIRE(not view::is_type_key("NDBC.fixed"));
  STATIC_REQUIRE(not view::is_type_key("ndbc.fixed station"));
  STATIC_REQUIRE(
      not view::is_type_key("ndbc." + std::string(view::max_state_key, 'a')));
}

TEST_CASE("a filter's words match anywhere, in any order", "[view][filter]") {
  STATIC_REQUIRE(view::matches_words(path, "noaa tide"));
  STATIC_REQUIRE(view::matches_words(path, "tide  noaa "));
  STATIC_REQUIRE(view::matches_words(path, "predict"));
  STATIC_REQUIRE(not view::matches_words(path, "noaa buoys"));
  STATIC_REQUIRE(view::matches_words(path, ""));
  STATIC_REQUIRE(view::matches_words(path, "  "));
}
