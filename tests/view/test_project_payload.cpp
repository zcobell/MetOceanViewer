// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// build_project_payload: one feature per project station, in order, each
// named ProjectStationRef{layer, position}.

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/point_index.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/station_ref.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;

core::Location at(double lat, double lon) {
  const auto location = core::Location::make({.lat = lat, .lon = lon});
  REQUIRE(location.has_value());
  return *location;
}

}  // namespace

TEST_CASE("a project payload holds its stations in order", "[view][payload]") {
  const std::vector stations{at(30.4, -87.2), at(29.3, -94.8)};
  const auto payload = view::build_project_payload(view::LayerId{7}, stations);
  CHECK(
      payload.geojson() ==
      R"({"type":"FeatureCollection","features":[)"
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-87.2,30.4]},"properties":{}},)"
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-94.8,29.3]},"properties":{}}]})");
  CHECK(payload.size() == 2);
  CHECK(std::vector(payload.refs().begin(), payload.refs().end()) ==
        std::vector{
            view::ProjectStationRef{.layer = view::LayerId{7}, .station = 0},
            view::ProjectStationRef{.layer = view::LayerId{7}, .station = 1}});
  CHECK(payload.index().size() == 2);
  const auto nearest = payload.index().nearest_in_mercator(
      core::to_mercator(stations[1]),
      *core::MercatorDistance::in_world_widths(0.0));
  CHECK(nearest.transform([](const core::Neighbor& n) { return n.index; }) ==
        std::uint32_t{1});
  CHECK(payload == view::build_project_payload(view::LayerId{7}, stations));
  CHECK(payload != view::build_project_payload(view::LayerId{8}, stations));
}

TEST_CASE("an empty project layer has an empty payload", "[view][payload]") {
  const auto payload = view::build_project_payload(view::LayerId{1}, {});
  CHECK(payload.geojson() == R"({"type":"FeatureCollection","features":[]})");
  CHECK(payload.size() == 0);
  CHECK(payload.index().empty());
}
