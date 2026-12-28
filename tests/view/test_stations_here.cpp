// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// view::stations_here and view::parting_box (docs/gui-design.md section 5.3,
// decision 154): which markers lie on a station's, against brute force over
// random stations and on the shipped catalogs, and whether zooming in parts
// them.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/filter_map.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/must.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/parting_box.hpp"
#include "mov/view/pick.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/station_payload.hpp"
#include "mov/view/station_ref.hpp"
#include "snapshot_layers.hpp"
#include "view_test_support.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;
using Catch::Matchers::WithinAbs;
using mov::test::view::mercator;
using mov::test::view::Ndbc;
using mov::test::view::scale_at;
using mov::test::view::Screen;
using mov::test::view::SnapshotPayloads;
using ST = core::StationType;

const core::TypeSet all_ndbc{ST::ndbc_buoy, ST::ndbc_fixed};

core::StationText text(std::string_view s) {
  auto t = core::StationText::make(std::string{s});
  REQUIRE(t.has_value());
  return *std::move(t);
}

io::CatalogEntry<Ndbc> buoy(const std::string& id, core::Location at) {
  auto made = core::StationId<Ndbc>::make(id);
  REQUIRE(made.has_value());
  return {.station = {.id = *std::move(made),
                      .name = text(id),
                      .location = at,
                      .validity = {}},
          .caps = {.owner = text(""),
                   .program = text(""),
                   .platform_type = text("buoy"),
                   .elevation = std::nullopt}};
}

view::StationRef buoy_ref(const std::string& id) {
  auto made = core::StationId<Ndbc>::make(id);
  REQUIRE(made.has_value());
  return view::CatalogRef<Ndbc>{.id = *std::move(made)};
}

view::StationPayload payload(std::vector<io::CatalogEntry<Ndbc>> entries) {
  auto c = io::NdbcCatalog::make({.generated = {}, .sources = {}},
                                 std::move(entries));
  REQUIRE(c.has_value());
  return view::build_station_payload(*c).payload;
}

view::PickLayer ndbc_layer(const view::StationPayload& p,
                           core::TypeSet shown = all_ndbc) {
  return view::CatalogPickLayer{
      .payload = p, .shown = shown, .layer = view::CatalogLayer::ndbc};
}

std::string id_of(const view::StationRef& ref) {
  return std::visit(
      core::Overloaded{[](const view::ProjectStationRef& r) {
                         return "project " + std::to_string(r.station);
                       },
                       [](const auto& r) { return std::string{r.id.value()}; }},
      ref);
}

std::vector<std::string> ids_of(const std::vector<view::StationHere>& here) {
  return core::to_vector(
      here | std::views::transform([](const auto& h) { return id_of(h.ref); }));
}

using Ids = std::vector<std::string>;

}  // namespace

TEST_CASE("stations_here: the markers that lie on a station's",
          "[view][here]") {
  const auto scale = scale_at(8.0);  // a gauge's radius is 5 px
  const Screen screen{mercator(0.25, 0.4), scale};
  const auto p = payload({buoy("41001", screen.location(0, 0)),
                          buoy("41002", screen.location(3.9, 0)),
                          buoy("41003", screen.location(0, 4.1)),
                          buoy("41004", screen.location(-7.8, 0))});
  const std::array layers{ndbc_layer(p)};
  CHECK(ids_of(view::stations_here(layers, buoy_ref("41001"),
                                   screen.point(0, 0), scale)) ==
        Ids{"41001", "41002"});
  // It does not chain: 41002 lies on 41001, and 41004 on neither.
  CHECK(ids_of(view::stations_here(layers, buoy_ref("41004"),
                                   screen.point(-7.8, 0), scale)) ==
        Ids{"41004"});
  // Twice as near, they are apart.
  const auto nearer = scale_at(9.0);
  CHECK(ids_of(view::stations_here(layers, buoy_ref("41001"),
                                   screen.point(0, 0), nearer)) ==
        Ids{"41001"});
}

TEST_CASE("stations_here: a smaller marker inside a larger one is on it",
          "[view][here]") {
  // At zoom 12 a gauge's radius is 11 px and a project station's 7.5: the
  // limit is 7.5 px.
  const auto scale = scale_at(12.0);
  const Screen screen{mercator(0.25, 0.4), scale};
  const auto p = payload({buoy("41001", screen.location(0, 0)),
                          buoy("41002", screen.location(5, 0))});
  const std::array stations{screen.location(7.4, 0), screen.location(7.6, 0)};
  const auto files = view::build_project_payload(view::LayerId{1}, stations);
  const std::array layers{ndbc_layer(p),
                          view::PickLayer{view::ProjectPickLayer{files}}};
  // The project's stations are drawn over the catalogs'.
  CHECK(view::stations_here(layers, buoy_ref("41001"), screen.point(0, 0),
                            scale) ==
        std::vector{view::StationHere{
                        .ref = view::ProjectStationRef{view::LayerId{1}, 0},
                        .layer = 0},
                    view::StationHere{.ref = buoy_ref("41001"), .layer = 1}});
  // And the other way round.
  CHECK(ids_of(view::stations_here(layers,
                                   view::ProjectStationRef{view::LayerId{1}, 0},
                                   screen.point(7.4, 0), scale)) ==
        Ids{"project 0", "project 1", "41001", "41002"});
}

TEST_CASE("stations_here: only what is drawn, but always the station itself",
          "[view][here]") {
  const auto scale = scale_at(8.0);
  const Screen screen{mercator(0.25, 0.4), scale};
  const auto p = payload({buoy("41001", screen.location(0, 0)),
                          buoy("41002", screen.location(1, 0))});
  const std::array hidden{ndbc_layer(p, core::TypeSet{ST::ndbc_fixed})};
  CHECK(ids_of(view::stations_here(hidden, buoy_ref("41001"),
                                   screen.point(0, 0), scale)) == Ids{"41001"});
  CHECK(ids_of(view::stations_here({}, buoy_ref("41001"), screen.point(0, 0),
                                   scale)) == Ids{"41001"});
  const std::array files_at{screen.location(1, 0)};
  const auto files = view::build_project_payload(view::LayerId{1}, files_at);
  const std::array layers{hidden[0],
                          view::PickLayer{view::ProjectPickLayer{files}}};
  CHECK(ids_of(view::stations_here(layers, buoy_ref("41001"),
                                   screen.point(0, 0), scale)) ==
        Ids{"41001", "project 0"});
}

TEST_CASE("stations_here across the antimeridian", "[view][here]") {
  const auto scale = scale_at(8.0);
  const Screen screen{mercator(1e-6, 0.4), scale};
  REQUIRE(screen.point(-3, 0).x() > 0.99);
  const auto p = payload({buoy("51001", screen.location(-3, 0)),
                          buoy("51002", screen.location(0, 0))});
  const std::array layers{ndbc_layer(p)};
  CHECK(ids_of(view::stations_here(layers, buoy_ref("51002"),
                                   screen.point(0, 0), scale)) ==
        Ids{"51001", "51002"});
}

TEST_CASE("stations_here is what the rule says of every station",
          "[view][here]") {
  struct Placed {
    view::StationRef ref;
    core::MercatorPoint at;
    double radius;
  };
  std::mt19937 random{7};  // NOLINT(*-msc51-cpp): the same stations each run
  std::uniform_real_distribution<double> spread{-20.0, 20.0};
  for (const double zoom : {2.0, 8.5, 12.0, 16.0}) {
    const auto scale = scale_at(zoom);
    const Screen screen{mercator(0.25, 0.4), scale};
    std::vector<io::CatalogEntry<Ndbc>> entries;
    std::vector<core::Location> stations;
    for (int i = 0; i < 60; ++i) {
      entries.push_back(buoy(std::to_string(41000 + i),
                             screen.location(spread(random), spread(random))));
      stations.push_back(screen.location(spread(random), spread(random)));
    }
    std::vector<Placed> placed = core::to_vector(
        std::views::iota(std::uint32_t{0},
                         static_cast<std::uint32_t>(stations.size())) |
        std::views::transform([&](std::uint32_t i) {
          return Placed{
              .ref = view::ProjectStationRef{.layer = view::LayerId{1},
                                             .station = i},
              .at = core::to_mercator(stations[i]),
              .radius =
                  view::marker_radius(view::MarkerKind::project, scale.zoom())
                      .value()};
        }));
    for (const auto& entry : entries) {
      placed.push_back(
          {.ref = view::CatalogRef<Ndbc>{.id = entry.station.id},
           .at = core::to_mercator(entry.station.location),
           .radius = view::marker_radius(view::MarkerKind::gauge, scale.zoom())
                         .value()});
    }
    const auto p = payload(entries);
    const auto files = view::build_project_payload(view::LayerId{1}, stations);
    const std::array layers{ndbc_layer(p),
                            view::PickLayer{view::ProjectPickLayer{files}}};
    std::size_t together = 0;
    for (const Placed& w : placed) {
      const Ids expected = core::filter_map(
          placed, [&](const Placed& s) -> std::optional<std::string> {
            const double apart =
                core::distance_in_mercator(w.at, s.at).world_widths() /
                scale.world_widths_per_pixel();
            return s.ref == w.ref or apart < 4.0 + std::abs(s.radius - w.radius)
                       ? std::optional{id_of(s.ref)}
                       : std::nullopt;
          });
      const auto here = view::stations_here(layers, w.ref, w.at, scale);
      CHECK(ids_of(here) == expected);
      together += here.size() > 1 ? 1U : 0U;
      // Mutual.
      for (const view::StationHere& other : here) {
        const auto at = std::ranges::find(placed, other.ref, &Placed::ref);
        REQUIRE(at != placed.end());
        CHECK(std::ranges::contains(
            view::stations_here(layers, at->ref, at->at, scale), w.ref,
            &view::StationHere::ref));
      }
    }
    CHECK(together > 30);
  }
}

TEST_CASE("stations_here on the shipped catalogs", "[view][here]") {
  const SnapshotPayloads payloads;
  const auto layers = payloads.layers();
  const auto here = [&](std::string_view gauge, double zoom) {
    return ids_of(view::stations_here(layers, SnapshotPayloads::ref_of(gauge),
                                      payloads.place_of(gauge),
                                      scale_at(zoom)));
  };
  // Pilottown: CO-OPS and NDBC give one platform two places, 37 m apart. Its
  // markers part only far in.
  for (const double zoom : {6.0, 9.0, 12.0}) {
    CHECK(here("8760721", zoom) == Ids{"8760721", "PILL1"});
  }
  CHECK(here("8760721", 16.0) == Ids{"8760721"});
  // Dauphin Island: the two share a place exactly, at any zoom.
  CHECK(here("8735180", 16.0) == Ids{"8735180", "DILA1"});
  // Tampa in the opening view (style zoom 4.1), and what the fly-out's
  // drawings show there.
  CHECK(here("8726674", 4.1).size() == 36);
  CHECK(here("8761927", 4.1).size() == 13);
  CHECK(here("8734383", 4.1).size() == 5);
}

namespace {

core::Location location(double lat, double lon) {
  const auto at = core::Location::make({.lat = lat, .lon = lon});
  REQUIRE(at.has_value());
  return *at;
}

}  // namespace

TEST_CASE("parting_box: where zooming in parts the stations", "[view][here]") {
  // At style zoom 12 a pixel is 360 / (512 * 4096) degrees of longitude.
  constexpr double pixel = 360.0 / (512.0 * 4096.0);
  const core::Location at = location(29.0, -89.0);
  const auto east = [&](double pixels) {
    return location(29.0, -89.0 + (pixels * pixel));
  };
  CHECK_FALSE(view::parting_box({}));
  CHECK_FALSE(view::parting_box(std::array{at}));
  CHECK_FALSE(view::parting_box(std::array{at, at}));
  CHECK_FALSE(view::parting_box(std::array{at, east(21.9)}));
  const auto box = mov::test::must(
      view::parting_box(std::array{east(22.1), at, location(28.99999, -89.0)}));
  CHECK_THAT(box.south_west.lat(), WithinAbs(28.99999, 1e-9));
  CHECK_THAT(box.south_west.lon(), WithinAbs(-89.0, 1e-9));
  CHECK_THAT(box.north_east.lat(), WithinAbs(29.0, 1e-9));
  CHECK_THAT(box.north_east.lon(), WithinAbs(-89.0 + (22.1 * pixel), 1e-9));
  // North to south counts as well.
  CHECK(view::parting_box(std::array{at, location(29.01, -89.0)}));
  // Two either side of the antimeridian: no flight.
  CHECK_FALSE(view::parting_box(
      std::array{location(52.0, 179.99), location(52.0, -179.99)}));
}
