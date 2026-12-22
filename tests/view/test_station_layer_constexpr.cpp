// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The station-layer table (mov/view/station_layer.hpp): the draw order of
// docs/gui-design.md section 5.2, read from the top.

#include <catch2/catch_test_macros.hpp>

#include "mov/core/provider/station_type.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/station_layer.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using ST = core::StationType;
using view::CatalogLayer;

}  // namespace

TEST_CASE("the catalog layers stack as section 5.2 draws them",
          "[view][layers]") {
  // Top to bottom: the project layers (decision 108: a user's own
  // stations are never hidden), then CO-OPS gauges, NDBC, USGS, CO-OPS
  // predictions.
  STATIC_REQUIRE(view::project_layer_rank == 0);
  STATIC_REQUIRE(view::project_layer_rank <
                 view::rank_of(CatalogLayer::coops_gauges));
  STATIC_REQUIRE(view::rank_of(CatalogLayer::coops_gauges) <
                 view::rank_of(CatalogLayer::ndbc));
  STATIC_REQUIRE(view::rank_of(CatalogLayer::ndbc) <
                 view::rank_of(CatalogLayer::usgs));
  STATIC_REQUIRE(view::rank_of(CatalogLayer::usgs) <
                 view::rank_of(CatalogLayer::coops_predictions));
  STATIC_REQUIRE(view::rank_of(CatalogLayer::coops_predictions) ==
                 view::catalog_layer_table.size());
}

TEST_CASE("each catalog layer draws its types with its marker",
          "[view][layers]") {
  STATIC_REQUIRE(
      view::info(CatalogLayer::coops_gauges).types ==
      core::TypeSet{ST::coops_water_level, ST::coops_met, ST::coops_air_gap});
  STATIC_REQUIRE(view::info(CatalogLayer::coops_gauges).marker ==
                 view::MarkerKind::gauge);
  STATIC_REQUIRE(view::info(CatalogLayer::coops_predictions).types ==
                 core::TypeSet{ST::coops_predictions});
  STATIC_REQUIRE(view::info(CatalogLayer::coops_predictions).marker ==
                 view::MarkerKind::prediction);
  STATIC_REQUIRE(view::info(CatalogLayer::usgs).types ==
                 core::TypeSet{ST::usgs_stream});
  STATIC_REQUIRE(view::info(CatalogLayer::ndbc).types ==
                 core::TypeSet{ST::ndbc_buoy, ST::ndbc_fixed});
  STATIC_REQUIRE(view::info(CatalogLayer::ndbc).layer == CatalogLayer::ndbc);
}
