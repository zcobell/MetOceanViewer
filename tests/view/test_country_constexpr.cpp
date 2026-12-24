// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The countries the Data tab groups networks by (mov/view/country.hpp).

#include <catch2/catch_test_macros.hpp>

#include "mov/view/country.hpp"

namespace {

namespace view = mov::view;

constexpr view::CountryCode canada = *view::CountryCode::make("CA");
constexpr view::CountryCode germany = *view::CountryCode::make("DE");
constexpr view::CountryCode unnamed = *view::CountryCode::make("ZZ");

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
  STATIC_REQUIRE(view::has_name(view::united_states));
  STATIC_REQUIRE(view::has_name(view::International{}));
  STATIC_REQUIRE(not view::has_name(unnamed));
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
