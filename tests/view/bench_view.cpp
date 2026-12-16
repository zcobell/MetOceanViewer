// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Hidden benchmarks ([.][benchmark]; docs/gui-design.md section 8): a
// payload build per station snapshot (the GeoJSON, the index and the
// tables, on the pool at startup and after each refresh), and a pick over
// the three provider layers at the snapshots' sizes. Run in a Release build:
//
//   build/release/tests/view/mov_view_tests "[benchmark]"

#include <array>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "mov/core/mercator.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/pick.hpp"
#include "mov/view/station_payload.hpp"
#include "mov/view/type_visibility.hpp"
#include "view_test_support.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;

io::StationCatalog snapshot(const char* provider) {
  return mov::test::view::snapshot_file(
      std::filesystem::path{MOV_TEST_REPO_DIR} / "data" / "stations" /
      (std::string{provider} + ".json.gz"));
}

view::StationPayload payload_of(const io::StationCatalog& catalog) {
  return std::visit(
      [](const auto& c) { return view::build_station_payload(c); }, catalog);
}

}  // namespace

TEST_CASE("payload builds per station snapshot", "[.][benchmark][view]") {
  for (const char* provider : {"noaa_coops", "usgs", "ndbc"}) {
    const io::StationCatalog catalog = snapshot(provider);
    BENCHMARK(std::string{"build_station_payload "} + provider) {
      return payload_of(catalog);
    };
  }
}

TEST_CASE("a pick over the three provider layers", "[.][benchmark][view]") {
  const auto coops = payload_of(snapshot("noaa_coops"));
  const auto usgs = payload_of(snapshot("usgs"));
  const auto ndbc = payload_of(snapshot("ndbc"));
  const auto shown = view::default_shown_types;
  const std::array layers{
      view::PickLayer{.payload = coops,
                      .enabled = shown,
                      .kind = view::MarkerKind::station},
      view::PickLayer{
          .payload = ndbc, .enabled = shown, .kind = view::MarkerKind::station},
      view::PickLayer{
          .payload = usgs, .enabled = shown, .kind = view::MarkerKind::station},
      view::PickLayer{.payload = coops,
                      .enabled = shown,
                      .kind = view::MarkerKind::prediction}};
  // Near Mobile Bay, where all three layers are dense.
  const auto pointer =
      core::to_mercator(*core::Location::make({.lat = 30.4, .lon = -88.0}));
  for (const double zoom : {5.0, 9.0, 13.0}) {
    const auto scale = mov::test::view::scale_at(zoom);
    BENCHMARK("pick at zoom " + std::to_string(static_cast<int>(zoom))) {
      return view::pick(layers, pointer, scale, view::pick_tolerance);
    };
  }
}

TEST_CASE("a pick zoomed out, where the reach holds thousands of stations",
          "[.][benchmark][view]") {
  const auto coops = payload_of(snapshot("noaa_coops"));
  const auto usgs = payload_of(snapshot("usgs"));
  const auto ndbc = payload_of(snapshot("ndbc"));
  const auto shown = view::default_shown_types;
  const std::array layers{
      view::PickLayer{.payload = coops,
                      .enabled = shown,
                      .kind = view::MarkerKind::station},
      view::PickLayer{
          .payload = ndbc, .enabled = shown, .kind = view::MarkerKind::station},
      view::PickLayer{
          .payload = usgs, .enabled = shown, .kind = view::MarkerKind::station},
      view::PickLayer{.payload = coops,
                      .enabled = shown,
                      .kind = view::MarkerKind::prediction}};
  struct Place {
    const char* name;
    core::Location location;
  };
  for (const Place& place :
       {Place{.name = "Washington DC",
              .location = *core::Location::make({.lat = 38.9, .lon = -77.04})},
        Place{.name = "Mobile Bay",
              .location = *core::Location::make({.lat = 30.4, .lon = -88.0})}}) {
    const auto pointer = core::to_mercator(place.location);
    for (const double zoom : {0.0, 1.0, 2.0, 3.0}) {
      const auto scale = mov::test::view::scale_at(zoom);
      // k: the stations within the tolerance of the pointer, all layers.
      std::size_t k = 0;
      for (const view::PickLayer& layer : layers) {
        layer.payload.get().index().for_each_within(
            pointer, scale.distance_of(view::pick_tolerance),
            [&k](const core::Neighbor&) { ++k; });
      }
      BENCHMARK(std::string{"pick at zoom "} +
                std::to_string(static_cast<int>(zoom)) + " over " +
                place.name + ", k = " + std::to_string(k)) {
        return view::pick(layers, pointer, scale, view::pick_tolerance);
      };
    }
  }
}
