// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Which quantities a network observes at all (mov/view/observed_choice.hpp).

#include <catch2/catch_test_macros.hpp>

#include "mov/core/datum.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/view/observed_choice.hpp"

namespace view = mov::view;

using mov::core::Quantity;
using mov::core::provider::Coops;
using mov::core::provider::Ndbc;
using mov::core::provider::Usgs;

TEST_CASE("each network's row has its quantities", "[view][observed]") {
  STATIC_REQUIRE(view::ObservedOf<Coops>::has(Quantity::water_level));
  STATIC_REQUIRE(view::ObservedOf<Coops>::has(Quantity::salinity));
  STATIC_REQUIRE_FALSE(view::ObservedOf<Coops>::has(Quantity::wave_height));
  STATIC_REQUIRE(view::ObservedOf<Usgs>::has(Quantity::discharge));
  STATIC_REQUIRE(view::ObservedOf<Usgs>::has(Quantity::water_level));
  STATIC_REQUIRE_FALSE(view::ObservedOf<Usgs>::has(Quantity::wind_speed));
  STATIC_REQUIRE(view::ObservedOf<Ndbc>::has(Quantity::wave_height));
  STATIC_REQUIRE_FALSE(view::ObservedOf<Ndbc>::has(Quantity::discharge));
}

TEST_CASE("a station's own zero is no datum to follow", "[view][observed]") {
  using mov::core::VerticalDatum;
  STATIC_REQUIRE_FALSE(view::RunDatum::of(VerticalDatum::stnd).has_value());
  STATIC_REQUIRE(view::RunDatum::of(VerticalDatum::navd88)
                     .transform(&view::RunDatum::value) ==
                 VerticalDatum::navd88);
}

TEST_CASE("a quantity that some network observes", "[view][observed]") {
  STATIC_REQUIRE(view::is_observed(Quantity::water_level));
  STATIC_REQUIRE(view::is_observed(Quantity::wave_height));
  STATIC_REQUIRE_FALSE(view::is_observed(Quantity::wind_u));
  // Not decided: NOAA's predictions beside a run of tides alone.
  STATIC_REQUIRE_FALSE(view::is_observed(Quantity::water_level_prediction));
}
