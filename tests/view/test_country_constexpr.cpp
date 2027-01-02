// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The regions the Data panel groups networks by, and their countries
// (mov/view/country.hpp).

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <string>
#include <string_view>

#include "mov/view/country.hpp"

namespace {

namespace view = mov::view;

using view::Region;

constexpr view::CountryCode australia = *view::CountryCode::make("AU");
constexpr view::CountryCode canada = *view::CountryCode::make("CA");
constexpr view::CountryCode germany = *view::CountryCode::make("DE");
constexpr view::CountryCode japan = *view::CountryCode::make("JP");
constexpr view::CountryCode new_zealand = *view::CountryCode::make("NZ");
constexpr view::CountryCode norway = *view::CountryCode::make("NO");
constexpr view::CountryCode unnamed = *view::CountryCode::make("ZZ");
constexpr view::Country north = *view::CountryCode::make("KP");
constexpr view::Country south = *view::CountryCode::make("KR");

}  // namespace

TEST_CASE("a country code is two ASCII capitals", "[view][country]") {
  STATIC_REQUIRE(view::CountryCode::make("US").has_value());
  STATIC_REQUIRE(view::united_states.view() == "US");
  STATIC_REQUIRE(not view::CountryCode::make("us").has_value());
  STATIC_REQUIRE(not view::CountryCode::make("USA").has_value());
  STATIC_REQUIRE(not view::CountryCode::make("U").has_value());
  STATIC_REQUIRE(not view::CountryCode::make("").has_value());
  STATIC_REQUIRE(not view::CountryCode::make("U1").has_value());
  STATIC_REQUIRE(canada < view::united_states);
}

TEST_CASE("a country's name", "[view][country]") {
  STATIC_REQUIRE(view::country_name(view::united_states) == "United States");
  STATIC_REQUIRE(view::country_name(germany) == "Germany");
  STATIC_REQUIRE(view::country_name(view::International{}) == "International");
  // A code with no row shows as itself.
  STATIC_REQUIRE(view::country_name(unnamed) == "ZZ");
}

TEST_CASE("a country's region", "[view][country]") {
  const auto region_of = [](std::string_view code) {
    return view::region_of(*view::CountryCode::make(code));
  };
  STATIC_REQUIRE(region_of("US") == Region::north_america);
  STATIC_REQUIRE(region_of("CA") == Region::north_america);
  for (const std::string_view code : {"GB", "DE", "NO", "FR", "IE"}) {
    INFO(code);
    CHECK(region_of(code) == Region::europe);
  }
  STATIC_REQUIRE(region_of("AU") == Region::australia_new_zealand);
  STATIC_REQUIRE(region_of("NZ") == Region::australia_new_zealand);
  STATIC_REQUIRE(region_of("JP") == Region::japan);
  STATIC_REQUIRE(view::region_of(view::International{}) ==
                 Region::international);
  // A country with no network is in none: the panel names no region for it.
  STATIC_REQUIRE(region_of("BR") == std::nullopt);
  STATIC_REQUIRE(region_of("ZZ") == std::nullopt);
}

TEST_CASE("every region, once", "[view][country]") {
  STATIC_REQUIRE(view::every_region ==
                 std::array{Region::north_america, Region::europe,
                            Region::australia_new_zealand, Region::japan,
                            Region::international});
  STATIC_REQUIRE(not view::is_region(Region{}));
}

TEST_CASE("a region's name and token", "[view][country]") {
  STATIC_REQUIRE(view::region_name(Region::north_america) == "North America");
  STATIC_REQUIRE(view::region_name(Region::europe) == "Europe");
  STATIC_REQUIRE(view::region_name(Region::australia_new_zealand) ==
                 "Australia and New Zealand");
  STATIC_REQUIRE(view::region_name(Region::japan) == "Japan");
  STATIC_REQUIRE(view::region_name(Region::international) == "International");
  STATIC_REQUIRE(view::region_token(Region::north_america) == "north_america");
  STATIC_REQUIRE(view::region_token(Region::europe) == "europe");
  STATIC_REQUIRE(view::region_token(Region::australia_new_zealand) ==
                 "australia_new_zealand");
  STATIC_REQUIRE(view::region_token(Region::japan) == "japan");
  STATIC_REQUIRE(view::region_token(Region::international) == "international");
}

TEST_CASE("a region of several countries does not say which",
          "[view][country]") {
  STATIC_REQUIRE(view::has_several_countries(Region::europe));
  STATIC_REQUIRE(view::has_several_countries(Region::australia_new_zealand));
  STATIC_REQUIRE(view::has_several_countries(Region::north_america));
  STATIC_REQUIRE(not view::has_several_countries(Region::japan));
  STATIC_REQUIRE(not view::has_several_countries(Region::international));
}

TEST_CASE("networks are listed by region, then country", "[view][country]") {
  // By region name: Australia and New Zealand, Europe, Japan, North
  // America.
  STATIC_REQUIRE(view::listed_before(new_zealand, germany));
  STATIC_REQUIRE(view::listed_before(norway, japan));
  STATIC_REQUIRE(view::listed_before(japan, canada));
  STATIC_REQUIRE(
      view::listed_before(view::united_states, view::International{}));
  STATIC_REQUIRE(
      not view::listed_before(view::International{}, view::united_states));
  // Within one, by country name.
  STATIC_REQUIRE(view::listed_before(canada, view::united_states));
  STATIC_REQUIRE(view::listed_before(australia, new_zealand));
  STATIC_REQUIRE(not view::listed_before(new_zealand, australia));
  STATIC_REQUIRE(not view::listed_before(germany, germany));
}

TEST_CASE("countries are listed A to Z, International last",
          "[view][country]") {
  STATIC_REQUIRE(view::country_before(canada, germany));
  STATIC_REQUIRE(view::country_before(germany, view::united_states));
  STATIC_REQUIRE(not view::country_before(view::united_states, germany));
  STATIC_REQUIRE(view::country_before(unnamed, view::International{}));
  STATIC_REQUIRE(not view::country_before(view::International{}, canada));
  STATIC_REQUIRE(
      not view::country_before(view::International{}, view::International{}));
}

TEST_CASE("two countries of one name are listed by code, equal ones together",
          "[view][country]") {
  // The table gives no two codes one name: a naming that does.
  constexpr auto before = [](const view::Country& a, const view::Country& b) {
    return view::detail::country_before(
        a, b, [](const view::Country&) { return std::string{"Korea"}; });
  };
  STATIC_REQUIRE(before(north, south));
  STATIC_REQUIRE(not before(south, north));
  STATIC_REQUIRE(not before(south, south));
  // Equal countries are neighbors once sorted, so their networks are too.
  STATIC_REQUIRE([before] {
    std::array listed{south, north, south};
    std::ranges::sort(listed, before);
    return listed == std::array{north, south, south};
  }());
}
