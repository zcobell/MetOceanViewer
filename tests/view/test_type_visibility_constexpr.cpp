// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Each station type's default visibility (mov/view/type_visibility.hpp).

#include <catch2/catch_test_macros.hpp>

#include "mov/core/provider/station_type.hpp"
#include "mov/view/type_visibility.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using ST = core::StationType;

}  // namespace

TEST_CASE("every station type is shown at first but the predictions",
          "[view][types]") {
  STATIC_REQUIRE(view::shown_by_default(ST::coops_water_level));
  STATIC_REQUIRE(view::shown_by_default(ST::coops_met));
  STATIC_REQUIRE(view::shown_by_default(ST::coops_air_gap));
  STATIC_REQUIRE(not view::shown_by_default(ST::coops_predictions));
  STATIC_REQUIRE(view::shown_by_default(ST::usgs_stream));
  STATIC_REQUIRE(view::shown_by_default(ST::ndbc_buoy));
  STATIC_REQUIRE(view::shown_by_default(ST::ndbc_fixed));
  STATIC_REQUIRE(view::default_shown_types ==
                 core::TypeSet{ST::coops_water_level, ST::coops_met,
                               ST::coops_air_gap, ST::usgs_stream,
                               ST::ndbc_buoy, ST::ndbc_fixed});
}
