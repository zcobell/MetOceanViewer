// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The remembered switches of the station types (mov/view/type_states.hpp;
// decision 122).

#include <catch2/catch_test_macros.hpp>

#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/view/type_states.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using ST = core::StationType;

}  // namespace

TEST_CASE("every type's switch is saved, on or off", "[view][type_states]") {
  const view::TypeStates saved = view::with_shown(
      {}, core::TypeSet{ST::usgs_stream, ST::coops_predictions});
  CHECK(saved.size() == core::app_station_types.size());
  CHECK(saved.at("usgs.stream"));
  CHECK(saved.at("noaa_coops.predictions"));
  CHECK_FALSE(saved.at("ndbc.buoy"));
}

TEST_CASE("a later version's type is kept", "[view][type_states]") {
  const view::TypeStates saved =
      view::with_shown({{"uk-ea.tide", true}}, core::TypeSet{});
  CHECK(saved.at("uk-ea.tide"));
  CHECK_FALSE(saved.at("usgs.stream"));
}
