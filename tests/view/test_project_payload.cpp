// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// build_project_payload: one feature per project station, in order, each
// named ProjectStationRef{layer, position} and marked with its layer's
// property; project_source: the project layers' payloads as one map source.

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/point_index.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/ring_step.hpp"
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
      payload.features() ==
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-87.2,30.4]},"properties":{"layer_7":true}},)"
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-94.8,29.3]},"properties":{"layer_7":true}})");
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
  CHECK(payload.features().empty());
  CHECK(payload.size() == 0);
  CHECK(payload.index().empty());
}

TEST_CASE("a project layer's property is named by its id", "[view][payload]") {
  const mov::io::PropertyName first = view::project_property(view::LayerId{0});
  const mov::io::PropertyName other = view::project_property(view::LayerId{42});
  const mov::io::PropertyName last = view::project_property(
      view::LayerId{std::numeric_limits<std::uint32_t>::max()});
  CHECK(first.view() == "layer_0");
  CHECK(other.view() == "layer_42");
  CHECK(last.view() == "layer_4294967295");
}

TEST_CASE("the project source holds every layer's features, in order",
          "[view][payload]") {
  const auto a = view::build_project_payload(view::LayerId{1},
                                             std::vector{at(30.4, -87.2)});
  const auto b = view::build_project_payload(
      view::LayerId{2}, std::vector{at(29.3, -94.8), at(28.0, -95.0)});
  const auto empty = view::build_project_payload(view::LayerId{3}, {});
  SECTION("none") {
    CHECK(view::project_source({}) ==
          R"({"type":"FeatureCollection","features":[]})");
  }
  SECTION("one is its own collection") {
    const std::vector<view::SourceLayer> one{{.payload = &a}};
    CHECK(view::project_source(one) ==
          R"({"type":"FeatureCollection","features":[)" + a.features() + "]}");
  }
  SECTION("several, an empty one among them") {
    const std::vector<view::SourceLayer> all{
        {.payload = &b}, {.payload = &empty}, {.payload = &a}};
    CHECK(
        view::project_source(all) ==
        R"({"type":"FeatureCollection","features":[)"
        R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-94.8,29.3]},"properties":{"layer_2":true}},)"
        R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-95,28]},"properties":{"layer_2":true}},)"
        R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-87.2,30.4]},"properties":{"layer_1":true}}]})");
  }
}

TEST_CASE("a nested ring's step is a property of its feature",
          "[view][payload]") {
  const std::vector places{at(1, 2), at(3, 4), at(5, 6), at(7, 8)};
  const auto payload = view::build_project_payload(view::LayerId{7}, places);
  const view::LayerRings rings{
      {},
      {.step = view::RingStep::make(1), .widest = view::RingStep::all[1]},
      {.step = view::RingStep::make(2), .widest = view::RingStep::all[2]},
      {.step = std::nullopt, .widest = view::RingStep::all[2]}};
  const auto feature = [](const char* coordinates, const char* properties) {
    return std::format(
        R"({{"type":"Feature","geometry":{{"type":"Point","coordinates":[{}]}},"properties":{{"layer_7":true{}}}}})",
        coordinates, properties);
  };
  const std::string nested = feature("2,1", "") + ',' +
                             feature("4,3", R"(,"ring_2":true)") + ',' +
                             feature("6,5", R"(,"ring_3":true)") + ',' +
                             feature("8,7", R"(,"undrawn":true)");
  CHECK(payload.features_with(rings) == nested);
  CHECK(payload.features_with({}) == payload.features());
  // Only the nested layer is written anew.
  const auto other = view::build_project_payload(view::LayerId{8}, places);
  CHECK(view::project_source(std::vector<view::SourceLayer>{
            {.payload = &payload, .rings = rings}, {.payload = &other}}) ==
        R"({"type":"FeatureCollection","features":[)" + nested + ',' +
            other.features() + "]}");
}
