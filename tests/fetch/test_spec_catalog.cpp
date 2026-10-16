// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The station catalog specs and the update check's (docs/providers-design.md
// §6.7, §6.8, §7), against the recorded lists of tests/fixtures/io/.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/station.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/catalog.hpp"
#include "mov/fetch/spec/github.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/io/warning.hpp"
#include "mov/io/wire/ndbc.hpp"
#include "spec_driver.hpp"
#include "spec_test_support.hpp"

namespace {

namespace core = mov::core;
namespace cat = mov::fetch::catalog;
using mov::fetch::OneStage;
using mov::fetch::TwoStages;
using mov::fetch::WireRequest;
using mov::fetch::test::at;
using mov::fetch::test::Canned;
using mov::fetch::test::fixture_text;
using mov::fetch::test::query_value;
using mov::fetch::test::SpecDriver;
using mov::fetch::test::url_of;
using CoopsPlan =
    TwoStages<cat::CoopsListsSpec, cat::CoopsBind, cat::CoopsDatumsSpec>;

std::optional<Canned> coops(std::string_view name) {
  return Canned{.body = fixture_text("io/coops/" + std::string{name})};
}

std::optional<Canned> coops_catalog(const WireRequest& w) {
  const std::string url = url_of(w.target);
  const std::string type = query_value(url, "type");
  if (type == "waterlevels") {
    return coops("stations_waterlevels.json");
  }
  if (type == "met") {
    return coops("stations_met.json");
  }
  if (type == "airgap") {
    return coops("stations_airgap.json");
  }
  if (type == "tidepredictions") {
    return coops("stations_tidepredictions.json");
  }
  if (url.find("/stations/8729840/datums.json") != std::string::npos) {
    return coops("datums.json");
  }
  if (url.find("/stations/9063020/datums.json") != std::string::npos) {
    return Canned{.status = 500, .body = "down"};
  }
  return coops("datums_null.json");
}

}  // namespace

TEST_CASE("a CO-OPS catalog is the merged lists, each station's datums added",
          "[fetch][spec][catalog]") {
  SpecDriver<CoopsPlan> driver{coops_catalog};
  const auto r = driver.run({}, mov::fetch::test::lenient(), at(2026, 10, 16));
  REQUIRE(r);
  REQUIRE(not r->value.empty());
  const auto find = [&](std::string_view id) {
    return std::ranges::find_if(
        r->value, [&](const auto& e) { return e.station.id.value() == id; });
  };
  const auto pensacola = find("8729840");
  REQUIRE(pensacola != r->value.end());
  CHECK(pensacola->caps.datums.has_value());
  // datums.json failed (lenient): the station stays, without a table.
  const auto buffalo = find("9063020");
  REQUIRE(buffalo != r->value.end());
  CHECK(not buffalo->caps.datums.has_value());
  CHECK(mov::fetch::test::count_fetch<mov::fetch::UnitFailed>(
            r->trail.warnings) == 1);
  CHECK(std::ranges::is_sorted(r->value, {},
                               [](const auto& e) { return e.station.id; }));
}

TEST_CASE("a CO-OPS list the metadata API refuses fails a strict build",
          "[fetch][spec][catalog]") {
  SpecDriver<CoopsPlan> driver{
      [](const WireRequest&) { return coops("mdapi_error_type.json"); }};
  const auto r = driver.run({}, {}, at(2026, 10, 16));
  REQUIRE(not r);
  CHECK(std::holds_alternative<mov::io::wire::ServiceError>(r.error().error));
}

TEST_CASE("a USGS catalog follows its pages and groups rows into sites",
          "[fetch][spec][catalog]") {
  int page = 0;
  SpecDriver<OneStage<cat::UsgsCatalogSpec>> driver{
      [&page](const WireRequest&) {
        return std::optional<Canned>{
            Canned{.body = fixture_text("io/usgs/catalog_page" +
                                        std::to_string(++page) + ".json")}};
      }};
  const auto r = driver.run({}, {}, at(2026, 10, 16));
  REQUIRE(r);
  CHECK(page == 3);
  CHECK(not r->value.empty());
  std::size_t series = 0;
  for (const auto& entry : r->value) {
    series += entry.caps.series.size();
  }
  CHECK(series == 14);
  CHECK(driver.sent().front().find("parameter_code=00060,00065,62620,62619") !=
        std::string::npos);
}

TEST_CASE("USGS sites whose rows repeat a series are left out",
          "[fetch][spec][catalog]") {
  auto parsed = cat::UsgsCatalogSpec::parse(
      {}, {.text = fixture_text("io/usgs/catalog_page3.json")}, {});
  REQUIRE(parsed);
  const auto rows =
      std::get<mov::io::wire::usgs::CatalogPage>(parsed->value).rows;
  REQUIRE(not rows.empty());
  auto twice = rows;
  twice.insert(twice.end(), rows.begin(), rows.end());
  const auto grouped = cat::group_sites(twice);
  CHECK(grouped.value.empty());
  REQUIRE(grouped.warnings.size() == 1);
  CHECK(grouped.warnings.front().subject == "duplicate_series");
  CHECK(cat::group_sites(rows).warnings.empty());
}

TEST_CASE("an NDBC catalog keeps every station but the DART-only ones",
          "[fetch][spec][catalog]") {
  SpecDriver<OneStage<cat::NdbcCatalogSpec>> driver{[](const WireRequest& w) {
    CHECK(url_of(w.target) == "https://www.ndbc.noaa.gov/activestations.xml");
    return std::optional<Canned>{
        Canned{.body = fixture_text("io/ndbc/activestations.xml"),
               .content_type = "text/xml"}};
  }};
  const auto r = driver.run({}, {}, at(2026, 10, 16));
  REQUIRE(r);
  CHECK(not r->value.empty());
  const auto listed = mov::io::wire::ndbc::read_active_stations(
      fixture_text("io/ndbc/activestations.xml"), {});
  REQUIRE(listed);
  REQUIRE(not listed->value.empty());
  auto dart_only = listed->value.front();
  dart_only.feeds = {
      .met = false, .currents = false, .water_quality = false, .dart = true};
  CHECK(not cat::serves_standard_met(dart_only));
  dart_only.feeds.met = true;
  CHECK(cat::serves_standard_met(dart_only));
}

TEST_CASE("the update check reads the latest release and its ETag",
          "[fetch][spec][github]") {
  using Plan = OneStage<mov::fetch::github::ReleaseSpec>;
  SECTION("a release") {
    SpecDriver<Plan> driver{[](const WireRequest& w) {
      CHECK(w.if_none_match == std::optional<std::string>{"W/\"old\""});
      return std::optional<Canned>{
          Canned{.body = fixture_text("io/github/latest_release.json"),
                 .etag = "W/\"new\""}};
    }};
    const auto r = driver.run({.etag = "W/\"old\""}, {}, at(2026, 10, 16));
    REQUIRE(r);
    CHECK(r->value.info.tag == "v4.5.1");
    CHECK(r->value.etag == "W/\"new\"");
  }
  SECTION("not modified is a failed fetch the caller reads as skipped") {
    SpecDriver<Plan> driver{[](const WireRequest&) {
      return std::optional<Canned>{Canned{.status = 304, .body = ""}};
    }};
    const auto r = driver.run({.etag = "W/\"old\""}, {}, at(2026, 10, 16));
    REQUIRE(not r);
    const auto* http = std::get_if<mov::fetch::HttpError>(&r.error().error);
    REQUIRE(http != nullptr);
    CHECK(http->status == 304);
  }
}
