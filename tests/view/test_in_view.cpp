// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// view::count_in_view (docs/gui-design.md sections 5.4, 6.6): the Data
// tab's counts per type and the stations drawn, in a box, across the
// antimeridian, and checked against a scan of every station on the
// snapshots.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/in_view.hpp"
#include "mov/view/station_payload.hpp"
#include "mov/view/type_visibility.hpp"
#include "view_test_support.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using mov::test::view::catalog_from_text;
using mov::test::view::Coops;
using mov::test::view::Ndbc;
using ST = core::StationType;

std::string catalog_text(std::string_view provider, std::string_view stations) {
  return std::string{
             R"({"format":"metoceanviewer-stations","version":"1.0","provider":")"} +
         std::string{provider} +
         R"(","generated":"2026-10-15T12:00:00Z","sources":[],"stations":[)" +
         std::string{stations} + "]}";
}

core::MercatorBox box(double west, double width, double north, double south) {
  const auto b = core::MercatorBox::make(
      {.west = west, .width = width, .north = north, .south = south});
  REQUIRE(b.has_value());
  return *b;
}

/// The box of the degrees given: west and east longitude, north and south
/// latitude (east may be less than west: across the antimeridian).
core::MercatorBox degrees(double west, double east, double north,
                          double south) {
  const auto at = [](double lat, double lon) {
    const auto l = core::Location::make({.lat = lat, .lon = lon});
    REQUIRE(l.has_value());
    return core::to_mercator(*l);
  };
  const core::MercatorPoint nw = at(north, west);
  const core::MercatorPoint se = at(south, east);
  const double width =
      se.x() >= nw.x() ? se.x() - nw.x() : se.x() - nw.x() + 1.0;
  return box(nw.x(), width, nw.y(), se.y());
}

/// The counts by brute force: every station, the box's contains().
view::InViewCounts scanned(const view::StationPayload& payload,
                           const core::MercatorBox& b, core::TypeSet shown,
                           const auto& catalog) {
  view::InViewCounts counts;
  std::size_t i = 0;
  for (const auto& entry : catalog.entries()) {
    const core::TypeSet types = core::station_types(entry.caps);
    if (types.empty()) {
      continue;
    }
    REQUIRE(payload.stations()[i].types == types);
    ++i;
    if (not b.contains(core::to_mercator(entry.station.location))) {
      continue;
    }
    for (const ST t : core::every_station_type) {
      if (types.contains(t)) {
        ++counts.by_type[static_cast<std::size_t>(t)];
      }
    }
    if (not(types & shown).empty()) {
      ++counts.drawn;
    }
  }
  return counts;
}

}  // namespace

TEST_CASE("the stations in view, per type and drawn", "[view][in_view]") {
  const auto catalog = catalog_from_text<Coops>(catalog_text(
      "noaa_coops",
      R"({"id":"8729840","name":"Pensacola","lon":-87.2112,"lat":30.4044,"coops":{"observed":["six_minute"],"met":["wind"]}},
{"id":"8735180","name":"Dauphin Island","lon":-88.075,"lat":30.25,"coops":{"observed":["six_minute"]}},
{"id":"8517986","name":"Air gap","lon":-74.044831,"lat":40.606224,"coops":{"air_gap":true}},
{"id":"8729108","name":"Panama City","lon":-85.6669,"lat":30.1523,"coops":{"predictions":"any_interval"}})"));
  const auto payload = view::build_station_payload(catalog);
  const core::TypeSet shown = view::default_shown_types;

  // The northern Gulf coast: three stations, not New York's.
  const core::MercatorBox gulf = degrees(-90, -84, 31, 29);
  const view::InViewCounts counts = view::count_in_view(payload, gulf, shown);
  CHECK(counts.of(ST::coops_water_level) == 2);
  CHECK(counts.of(ST::coops_met) == 1);
  CHECK(counts.of(ST::coops_air_gap) == 0);
  // Counted though not shown: the row says what switching it on would draw.
  CHECK(counts.of(ST::coops_predictions) == 1);
  CHECK(counts.of(ST::usgs_stream) == 0);
  // Pensacola has two types and is drawn once; Panama City is not drawn.
  CHECK(counts.drawn == 2);
  CHECK(counts == scanned(payload, gulf, shown, catalog));

  // With the predictions shown, Panama City is drawn too.
  const core::TypeSet all = shown | core::TypeSet{ST::coops_predictions};
  CHECK(view::count_in_view(payload, gulf, all).drawn == 3);
  // With nothing shown, the types are still counted.
  const view::InViewCounts none =
      view::count_in_view(payload, gulf, core::TypeSet{});
  CHECK(none.drawn == 0);
  CHECK(none.of(ST::coops_water_level) == 2);

  // The whole world, and an empty stretch of ocean.
  CHECK(view::count_in_view(payload, box(0, 1, 0, 1), all).drawn == 4);
  CHECK(view::count_in_view(payload, degrees(-40, -30, 10, 0), all) ==
        view::InViewCounts{});
}

TEST_CASE("a view across the antimeridian counts both sides",
          "[view][in_view]") {
  const auto catalog = catalog_from_text<Ndbc>(catalog_text(
      "ndbc",
      R"({"id":"51000","name":"west of it","lon":179.5,"lat":0,"ndbc":{"platform_type":"buoy"}},
{"id":"51001","name":"east of it","lon":-179.5,"lat":0,"ndbc":{"platform_type":"buoy"}},
{"id":"51002","name":"far","lon":-170,"lat":0,"ndbc":{"platform_type":"fixed"}})"));
  const auto payload = view::build_station_payload(catalog);
  const core::MercatorBox across = degrees(179, -179, 1, -1);
  REQUIRE(across.crosses_antimeridian());
  const auto counts =
      view::count_in_view(payload, across, view::default_shown_types);
  CHECK(counts.of(ST::ndbc_buoy) == 2);
  CHECK(counts.of(ST::ndbc_fixed) == 0);
  CHECK(counts.drawn == 2);
}

TEST_CASE("the counts match a scan of every station on the snapshots",
          "[view][in_view]") {
  // Views of the US coasts at a few zooms, and one across the antimeridian
  // (the Aleutians and Hawaii's buoys).
  const std::array views{
      degrees(-98, -60, 47, 23), degrees(-90.5, -86.5, 31.5, 29.5),
      degrees(-76.2, -75.9, 37.1, 36.9), degrees(160, -150, 60, 15)};
  for (const std::string_view provider : {"noaa_coops", "usgs", "ndbc"}) {
    INFO(provider);
    const auto snapshot = mov::test::view::snapshot_file(
        std::filesystem::path{MOV_TEST_REPO_DIR} / "data" / "stations" /
        (std::string{provider} + ".json.gz"));
    std::visit(
        [&](const auto& catalog) {
          const auto payload = view::build_station_payload(catalog);
          for (const core::MercatorBox& b : views) {
            for (const core::TypeSet shown :
                 {view::default_shown_types, core::TypeSet{},
                  core::TypeSet{ST::coops_predictions, ST::ndbc_fixed}}) {
              CHECK(view::count_in_view(payload, b, shown) ==
                    scanned(payload, b, shown, catalog));
            }
          }
        },
        snapshot);
  }
}
