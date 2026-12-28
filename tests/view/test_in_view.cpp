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
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/catalogs.hpp"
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
using mov::test::box;
using mov::test::catalog_text;
using mov::test::degrees;

/// A shown set as its type tokens, for a CAPTURE.
std::string types_of(core::TypeSet shown) {
  std::string out;
  for (const ST t : core::every_station_type) {
    if (shown.contains(t)) {
      out += std::string{core::to_token(t)} + " ";
    }
  }
  return out;
}

/// The counts by brute force, from the catalog alone: every station's
/// types and the box's contains().
view::InViewCounts scanned(const core::MercatorBox& b, core::TypeSet shown,
                           const auto& catalog) {
  view::InViewCounts counts;
  for (const auto& entry : catalog.entries()) {
    const core::TypeSet types = core::station_types(entry.caps);
    if (types.empty()) {
      continue;
    }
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
  const auto catalog = catalog_from_text<Coops>(
      catalog_text("noaa_coops", mov::test::four_coops_stations));
  const auto payload = view::build_station_payload(catalog).payload;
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
  CHECK(counts == scanned(gulf, shown, catalog));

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
  const auto payload = view::build_station_payload(catalog).payload;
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
          const auto payload = view::build_station_payload(catalog).payload;
          for (std::size_t v = 0; v < views.size(); ++v) {
            for (const core::TypeSet shown :
                 {view::default_shown_types, core::TypeSet{},
                  core::TypeSet{ST::coops_predictions, ST::ndbc_fixed}}) {
              CAPTURE(v, types_of(shown));
              const view::InViewCounts counts =
                  view::count_in_view(payload, views[v], shown);
              CHECK(counts == scanned(views[v], shown, catalog));
              if (v == 0 and shown == view::default_shown_types) {
                // The continental view draws some of every provider.
                CHECK(counts.drawn > 0);
              }
            }
          }
        },
        snapshot);
  }
}

TEST_CASE("sum_of_known sums the counts there are, and knows none of none",
          "[view][in_view]") {
  using Count = std::optional<std::uint32_t>;
  STATIC_REQUIRE(view::sum_of_known(std::array{Count{2}, Count{}, Count{3}}) ==
                 5U);
  STATIC_REQUIRE(view::sum_of_known(std::array{Count{}, Count{0}}) == 0U);
  STATIC_REQUIRE_FALSE(
      view::sum_of_known(std::array{Count{}, Count{}}).has_value());
  STATIC_REQUIRE_FALSE(view::sum_of_known(std::array<Count, 0>{}).has_value());
}
