// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// view::build_station_payload (docs/gui-design.md section 5.2): the GeoJSON
// of each provider, the USGS `active` rule, and the payload invariant on
// every readable catalog fixture and on the three station snapshots, the
// GeoJSON parsed back with nlohmann/json (tests may include it).

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/mercator.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/fixture.hpp"
#include "mov/view/station_payload.hpp"
#include "mov/view/station_ref.hpp"
#include "view_test_support.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;
using mov::test::view::catalog_from_text;
using mov::test::view::Coops;
using mov::test::view::Ndbc;
using mov::test::view::Usgs;
using Json = nlohmann::ordered_json;
using ST = core::StationType;

template <class P>
view::StationRef ref(std::string_view id) {
  const auto made = core::StationId<P>::make(id);
  REQUIRE(made.has_value());
  return view::CatalogRef<P>{.id = *made};
}

/// The catalog file's text around its stations.
std::string catalog_text(std::string_view provider, std::string_view stations) {
  return std::string{
             R"({"format":"metoceanviewer-stations","version":"1.0","provider":")"} +
         std::string{provider} +
         R"(","generated":"2026-10-15T12:00:00Z","sources":[],"stations":[)" +
         std::string{stations} + "]}";
}

/// Whether the payload holds the station `i` the way its catalog entry
/// describes it: the same position in the GeoJSON and in the index, the
/// types as properties, and `active` exactly where usgs_site_current says.
template <class P>
void check_station(const view::StationPayload& payload, const Json& feature,
                   std::size_t i, const io::CatalogEntry<P>& entry,
                   std::chrono::sys_days generated) {
  CHECK(payload.refs()[i] ==
        view::StationRef{view::CatalogRef<P>{.id = entry.station.id}});
  const core::TypeSet types = core::station_types(entry.caps);
  CHECK(payload.types()[i] == types);
  CHECK(not types.empty());

  const core::Location& at = entry.station.location;
  CHECK(feature.at("type") == "Feature");
  CHECK(feature.at("geometry").at("type") == "Point");
  CHECK(feature.at("geometry").at("coordinates") ==
        Json::array({at.lon(), at.lat()}));

  Json expected = Json::object();
  for (const ST t : core::station_types_of<P>()) {
    if (types.contains(t)) {
      expected[std::string{core::to_token(t)}] = true;
    }
  }
  if constexpr (std::same_as<P, Usgs>) {
    if (not view::usgs_site_current(entry.caps, generated)) {
      expected["active"] = false;
    }
  }
  CHECK(feature.at("properties") == expected);

  bool indexed = false;
  payload.index().for_each_within(
      core::to_mercator(at), *core::MercatorDistance::in_world_widths(0.0),
      [&](const core::Neighbor& n) { indexed = indexed or n.index == i; });
  CHECK(indexed);
}

/// The payload invariant (docs/gui-design.md section 5.2): feature i, point
/// i, refs[i] and types[i] are station i of the catalog's stations that
/// have a type, in catalog order.
template <class P>
void check_invariant(const io::Catalog<P>& catalog) {
  const view::StationPayload payload = view::build_station_payload(catalog);
  const Json doc = Json::parse(payload.geojson());
  REQUIRE(doc.at("type") == "FeatureCollection");
  const Json& features = doc.at("features");

  std::vector<const io::CatalogEntry<P>*> drawn;
  for (const auto& e : catalog.entries()) {
    if (not core::station_types(e.caps).empty()) {
      drawn.push_back(&e);
    }
  }
  REQUIRE(payload.size() == drawn.size());
  REQUIRE(payload.refs().size() == drawn.size());
  REQUIRE(payload.types().size() == drawn.size());
  REQUIRE(payload.index().size() == drawn.size());
  REQUIRE(features.size() == drawn.size());
  const auto generated =
      std::chrono::floor<std::chrono::days>(catalog.header().generated);
  for (std::size_t i = 0; i < drawn.size(); ++i) {
    check_station(payload, features[i], i, *drawn[i], generated);
  }
}

void check_invariant(const io::StationCatalog& catalog) {
  std::visit([](const auto& c) { check_invariant(c); }, catalog);
}

}  // namespace

TEST_CASE("a CO-OPS payload holds the stations that have a type",
          "[view][payload]") {
  const auto catalog = catalog_from_text<Coops>(catalog_text(
      "noaa_coops",
      R"({"id":"8729840","name":"Pensacola","lon":-87.2112,"lat":30.4044,"coops":{"observed":["six_minute"],"met":["wind"],"predictions":"any_interval"}},
{"id":"8517986","name":"Air gap","lon":-74.044831,"lat":40.606224,"coops":{"air_gap":true}},
{"id":"8410140","name":"Eastport","lon":-66.982,"lat":44.904,"coops":{"predictions":"any_interval"}},
{"id":"8410000","name":"Subordinate","lon":-67,"lat":44.9,"coops":{"predictions":"hilo_only"}},
{"id":"8400000","name":"Nothing","lon":-68,"lat":44,"coops":{}})"));
  REQUIRE(catalog.size() == 5);
  const auto payload = view::build_station_payload(catalog);
  // In catalog (id) order, without the two stations that have no type.
  CHECK(
      payload.geojson() ==
      R"({"type":"FeatureCollection","features":[)"
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-66.982,44.904]},"properties":{"predictions":true}},)"
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-74.044831,40.606224]},"properties":{"air_gap":true}},)"
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-87.2112,30.4044]},"properties":{"water_level":true,"met":true}}]})");
  CHECK(std::vector(payload.refs().begin(), payload.refs().end()) ==
        std::vector{ref<Coops>("8410140"), ref<Coops>("8517986"),
                    ref<Coops>("8729840")});
  CHECK(std::vector(payload.types().begin(), payload.types().end()) ==
        std::vector{core::TypeSet{ST::coops_predictions},
                    core::TypeSet{ST::coops_air_gap},
                    core::TypeSet{ST::coops_water_level, ST::coops_met}});
  CHECK(payload.index().size() == 3);
  check_invariant(catalog);
}

TEST_CASE("an NDBC payload: buoys and fixed stations", "[view][payload]") {
  const auto catalog = catalog_from_text<Ndbc>(catalog_text(
      "ndbc",
      R"({"id":"41001","name":"a","lon":-72.317,"lat":34.724,"ndbc":{"platform_type":"buoy"}},
{"id":"BURL1","name":"b","lon":-89.428,"lat":28.905,"ndbc":{"platform_type":"fixed"}},
{"id":"TPLM2","name":"c","lon":-76.436,"lat":38.899,"ndbc":{}})"));
  const auto payload = view::build_station_payload(catalog);
  CHECK(
      payload.geojson() ==
      R"({"type":"FeatureCollection","features":[)"
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-72.317,34.724]},"properties":{"buoy":true}},)"
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-89.428,28.905]},"properties":{"fixed":true}},)"
      R"({"type":"Feature","geometry":{"type":"Point","coordinates":[-76.436,38.899]},"properties":{"fixed":true}}]})");
  check_invariant(catalog);
}

TEST_CASE("an empty catalog makes an empty payload", "[view][payload]") {
  const auto catalog = catalog_from_text<Ndbc>(catalog_text("ndbc", ""));
  const auto payload = view::build_station_payload(catalog);
  CHECK(payload.geojson() == R"({"type":"FeatureCollection","features":[]})");
  CHECK(payload.size() == 0);
  CHECK(payload.index().empty());
  CHECK(payload == view::build_station_payload(catalog));
}

TEST_CASE("a USGS site is inactive when every series ended a while before",
          "[view][payload]") {
  // Generated 2026-10-15: current back to 2026-09-15.
  const auto series = [](std::string_view id, std::string_view last) {
    std::string s =
        R"({"id":")" + std::string{id} +
        R"(","parameter":"00065","statistic":"00011","first":"2001-01-01")";
    if (not last.empty()) {
      s += R"(,"last":")" + std::string{last} + R"(")";
    }
    return s + "}";
  };
  const auto site = [](std::string_view id, double lon,
                       const std::string& series_json) {
    return R"({"id":")" + std::string{id} + R"(","name":"","lon":)" +
           std::to_string(lon) + R"(,"lat":30,"usgs":{"series":[)" +
           series_json + "]}}";
  };
  const auto catalog = catalog_from_text<Usgs>(catalog_text(
      "usgs",
      site("USGS-01", -90, series("00000000000000000000000000000001", "")) +
          "," +
          site("USGS-02", -91,
               series("00000000000000000000000000000002", "2026-09-15")) +
          "," +
          site("USGS-03", -92,
               series("00000000000000000000000000000003", "2026-09-14")) +
          "," +
          site("USGS-04", -93,
               series("00000000000000000000000000000004", "2020-01-01") + "," +
                   series("00000000000000000000000000000005", "2026-10-14")) +
          "," + site("USGS-05", -94, "")));
  REQUIRE(catalog.size() == 5);
  const auto payload = view::build_station_payload(catalog);
  const Json doc = Json::parse(payload.geojson());
  const auto properties = [&doc](std::size_t i) {
    return doc.at("features").at(i).at("properties");
  };
  CHECK(properties(0) == Json{{"stream", true}});  // ongoing
  CHECK(properties(1) == Json{{"stream", true}});  // 30 days before
  CHECK(properties(2) == Json{{"stream", true}, {"active", false}});  // 31
  CHECK(properties(3) == Json{{"stream", true}});  // one series current
  CHECK(properties(4) == Json{{"stream", true}, {"active", false}});  // none
  check_invariant(catalog);
}

TEST_CASE("usgs_site_current at the edge of the window", "[view][payload]") {
  using std::chrono::days;
  const auto catalog = catalog_from_text<Usgs>(catalog_text(
      "usgs",
      R"({"id":"USGS-01","name":"","lon":-90,"lat":30,"usgs":{"series":[{"id":"00000000000000000000000000000001","parameter":"00065","statistic":"00011","last":"2026-09-15"}]}})"));
  const auto& caps = catalog.entries()[0].caps;
  const std::chrono::sys_days last =
      std::chrono::year{2026} / std::chrono::September / 15;
  CHECK(view::usgs_site_current(caps, last));
  CHECK(view::usgs_site_current(caps, last - days{365}));
  CHECK(view::usgs_site_current(caps, last + view::usgs_current_within));
  CHECK(not view::usgs_site_current(
      caps, last + view::usgs_current_within + days{1}));
}

TEST_CASE("the payload invariant holds on every catalog fixture",
          "[view][payload]") {
  for (const std::string_view name :
       {"coops_lists.json", "worked_example.json", "usgs.json", "ndbc.json",
        "empty_ndbc.json", "newer_minor.json"}) {
    INFO(name);
    check_invariant(mov::test::view::catalog_file(
        mov::test::fixture("io/station_catalog/" + std::string{name})));
  }
}

TEST_CASE("the payload invariant holds on the station snapshots",
          "[view][payload]") {
  for (const std::string_view provider : {"noaa_coops", "usgs", "ndbc"}) {
    INFO(provider);
    check_invariant(mov::test::view::snapshot_file(
        std::filesystem::path{MOV_TEST_REPO_DIR} / "data" / "stations" /
        (std::string{provider} + ".json.gz")));
  }
}
