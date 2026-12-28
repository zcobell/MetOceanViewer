// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Which stations stand at one place on the ground (mov/view/same_place.hpp),
// on made stations and on the bundled catalogs.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <ranges>
#include <string_view>
#include <variant>

#include "mov/core/geo.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/same_place.hpp"
#include "mov/view/station_ref.hpp"
#include "snapshot_layers.hpp"

namespace {

using mov::core::provider::Coops;
using mov::core::provider::Ndbc;
using mov::view::at_one_place;
using mov::view::PlacedStation;

[[nodiscard]] mov::core::Location location(double lat, double lon) {
  return mov::core::Location::make({.lat = lat, .lon = lon}).value();
}

template <class P>
[[nodiscard]] PlacedStation placed(std::string_view id, std::string_view name,
                                   mov::core::Location at) {
  return {.ref =
              mov::view::CatalogRef<P>{
                  .id = mov::core::StationId<P>::make(id).value()},
          .name = name,
          .at = at};
}

}  // namespace

TEST_CASE("stations within 100 m stand at one place", "[same-place]") {
  // 0.001 degrees of latitude are 111 m.
  const auto gauge = placed<Coops>("8729840", "Pensacola", location(30.4, -87));
  const auto near = placed<Ndbc>("42040", "A buoy", location(30.4008, -87));
  const auto far = placed<Ndbc>("42040", "A buoy", location(30.401, -87));
  CHECK(at_one_place(gauge, near));
  CHECK(at_one_place(near, gauge));
  CHECK_FALSE(at_one_place(gauge, far));
  CHECK_FALSE(at_one_place(far, gauge));
}

TEST_CASE("a gauge and NDBC's record of it stand at one place",
          "[same-place]") {
  const auto gauge = placed<Coops>("8729840", "Pensacola", location(30.4, -87));
  const auto two_km = location(30.418, -87);
  const auto record = [](std::string_view name, mov::core::Location at) {
    return placed<Ndbc>("PCLF1", name, at);
  };
  const auto twin = record("8729840 - Pensacola, FL", two_km);
  CHECK(at_one_place(gauge, twin));
  CHECK(at_one_place(twin, gauge));
  // Another's number, one that only begins the same, and one too far off.
  CHECK_FALSE(at_one_place(gauge, record("8729841 - Elsewhere", two_km)));
  CHECK_FALSE(at_one_place(gauge, record("87298401 - Elsewhere", two_km)));
  CHECK_FALSE(at_one_place(
      gauge, record("8729840 - Pensacola, FL", location(30.43, -87))));
  // Two of one network are not each other's records.
  CHECK_FALSE(at_one_place(gauge, placed<Coops>("8729841", "8729840", two_km)));
}

TEST_CASE("Pilottown's twin is found among the bundled stations",
          "[same-place][snapshot]") {
  const auto ndbc = mov::test::view::snapshot("ndbc");
  const auto coops = mov::test::view::snapshot("noaa_coops");
  const auto id = mov::core::StationId<Coops>::make("8760721").value();
  const auto* const pilottown =
      std::get<mov::io::Catalog<Coops>>(coops).find(id);
  REQUIRE(pilottown != nullptr);
  const PlacedStation here{.ref = mov::view::CatalogRef<Coops>{.id = id},
                           .name = pilottown->station.name.view(),
                           .at = pilottown->station.location};
  const auto entries = std::get<mov::io::Catalog<Ndbc>>(ndbc).entries();
  auto twins =
      entries | std::views::filter([&here](const auto& entry) {
        return at_one_place(
            here, {.ref = mov::view::CatalogRef<Ndbc>{.id = entry.station.id},
                   .name = entry.station.name.view(),
                   .at = entry.station.location});
      });
  REQUIRE(std::ranges::distance(twins) == 1);
  CHECK(twins.begin()->station.id.value() == "PILL1");
}
