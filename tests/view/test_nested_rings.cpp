// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// view::nest_rings (mov/view/nested_rings.hpp): the rings of project stations
// at one position, each a step wider than the one of the layer before it.

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/test/must.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/nested_rings.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/ring_step.hpp"

namespace core = mov::core;
namespace view = mov::view;
using mov::test::must;

namespace {

core::Location at(double lat, double lon) {
  return core::Location::make({.lat = lat, .lon = lon}).value();
}

const core::Location pensacola = at(30.4044, -87.2112);
const core::Location galveston = at(29.31, -94.793);

/// Layers of these stations, in order, and the rings nest_rings gives them.
std::vector<view::LayerRings> nested(
    const std::vector<std::vector<core::Location>>& stations) {
  const std::vector<view::ProjectPayload> layers = core::to_vector(
      std::views::iota(std::size_t{0}, stations.size()) |
      std::views::transform([&](std::size_t i) {
        return view::build_project_payload(
            view::LayerId{static_cast<std::uint32_t>(i)}, stations[i]);
      }));
  return view::nest_rings(core::to_vector(
      layers |
      std::views::transform([](const view::ProjectPayload& p) { return &p; })));
}

/// The ring of `index` in a nest whose widest is `widest`.
view::RingPlace ring(std::size_t index, std::size_t widest) {
  return {.step = must(view::RingStep::make(index)),
          .widest = must(view::RingStep::make(widest))};
}

/// A ring that is not drawn, in a nest of three.
const view::RingPlace undrawn{.step = std::nullopt,
                              .widest = must(view::RingStep::make(2))};

}  // namespace

TEST_CASE("a layer alone has the first ring everywhere", "[view][rings]") {
  CHECK(nested({}).empty());
  // Two stations at one position are one layer's: they do not nest.
  const auto rings = nested({{pensacola, pensacola, galveston}});
  REQUIRE(rings.size() == 1);
  CHECK(rings[0].empty());
  CHECK(view::ring_of(rings[0], 2) == view::RingPlace{});
  CHECK(view::RingPlace{} == ring(0, 0));
}

TEST_CASE("rings nest where layers have a station at one position",
          "[view][rings]") {
  SECTION("two layers") {
    const auto rings = nested({{pensacola, galveston}, {pensacola}});
    REQUIRE(rings.size() == 2);
    CHECK(rings[0] == view::LayerRings{ring(0, 1), ring(0, 0)});
    CHECK(rings[1] == view::LayerRings{ring(1, 1)});
  }
  SECTION("three layers, the second without the station") {
    const auto rings = nested({{pensacola}, {galveston}, {pensacola}});
    REQUIRE(rings.size() == 3);
    CHECK(rings[0] == view::LayerRings{ring(0, 1)});
    CHECK(rings[1].empty());
    CHECK(rings[2] == view::LayerRings{ring(1, 1)});
  }
  SECTION("three layers") {
    const auto rings = nested({{pensacola}, {pensacola}, {pensacola}});
    CHECK(rings == std::vector<view::LayerRings>{
                       {ring(0, 2)}, {ring(1, 2)}, {ring(2, 2)}});
  }
  SECTION("four layers: the three last are drawn") {
    const auto rings =
        nested({{pensacola}, {pensacola}, {pensacola}, {pensacola}});
    CHECK(rings == std::vector<view::LayerRings>{
                       {undrawn}, {ring(0, 2)}, {ring(1, 2)}, {ring(2, 2)}});
  }
  SECTION("two stations of one layer there have the same ring") {
    const auto rings = nested({{galveston}, {galveston, galveston}});
    CHECK(rings == std::vector<view::LayerRings>{{ring(0, 1)},
                                                 {ring(1, 1), ring(1, 1)}});
  }
}

TEST_CASE("one position is the same place to about a meter", "[view][rings]") {
  SECTION("coordinates kept as floats") {
    const core::Location rounded =
        at(static_cast<double>(30.4044F), static_cast<double>(-87.2112F));
    CHECK(nested({{pensacola}, {rounded}})[1] == view::LayerRings{ring(1, 1)});
  }
  SECTION("a hundred meters away") {
    CHECK(nested({{pensacola}, {at(30.4053, -87.2112)}})[1].empty());
  }
  SECTION("across the antimeridian") {
    CHECK(nested({{at(10, 180)}, {at(10, -180)}})[1] ==
          view::LayerRings{ring(1, 1)});
  }
  SECTION("a float and the double it was made of") {
    // All the digits a model's double has, over the Gulf and the east coast.
    CHECK(std::ranges::all_of(std::views::iota(0, 1000), [](int i) {
      const double lat = 25.0 + (i * 0.0173205080756887);
      const double lon = -98.0 + (i * 0.0271828182845904);
      return view::position_key(at(lat, lon)) ==
             view::position_key(
                 at(static_cast<double>(static_cast<float>(lat)),
                    static_cast<double>(static_cast<float>(lon))));
    }));
  }
  SECTION("latitude and longitude do not mix") {
    CHECK(view::position_key(at(-90, -180)) != view::position_key(at(-90, 0)));
    CHECK(view::position_key(at(90, 179.99999)) !=
          view::position_key(at(90, -180)));
  }
}
