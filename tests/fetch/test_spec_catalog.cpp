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

/// A build's header: when, and from where.
mov::io::CatalogHeader header() {
  return {.generated = at(2026, 10, 16), .sources = {}};
}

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
  const auto r = driver.run({.header = header()}, mov::fetch::test::lenient(),
                            at(2026, 10, 16));
  REQUIRE(r);
  REQUIRE(not r->value.empty());
  CHECK(r->value.header() == header());
  const auto* pensacola = r->value.find(
      mov::fetch::test::station<core::provider::Coops>("8729840"));
  REQUIRE(pensacola != nullptr);
  CHECK(pensacola->caps.datums.has_value());
  // datums.json failed (lenient): the station stays, without a table.
  const auto* buffalo = r->value.find(
      mov::fetch::test::station<core::provider::Coops>("9063020"));
  REQUIRE(buffalo != nullptr);
  CHECK(not buffalo->caps.datums.has_value());
  CHECK(mov::fetch::test::count_fetch<mov::fetch::UnitFailed>(
            r->trail.warnings) == 1);
}

TEST_CASE("a CO-OPS list the metadata API refuses fails a strict build",
          "[fetch][spec][catalog]") {
  SpecDriver<CoopsPlan> driver{
      [](const WireRequest&) { return coops("mdapi_error_type.json"); }};
  const auto r = driver.run({.header = header()}, {}, at(2026, 10, 16));
  REQUIRE(not r);
  CHECK(std::holds_alternative<mov::io::wire::ServiceError>(r.error().error));
}

TEST_CASE("the metadata API's 400 is read for its refusal (decision 40)",
          "[fetch][spec][catalog][decision-40]") {
  SECTION("a refusal envelope is the ServiceError it states") {
    SpecDriver<CoopsPlan> driver{[](const WireRequest&) {
      auto c = coops("mdapi_error_type.json");
      c->status = 400;
      return c;
    }};
    const auto r = driver.run({.header = header()}, {}, at(2026, 10, 16));
    REQUIRE(not r);
    const auto* e = std::get_if<mov::io::wire::ServiceError>(&r.error().error);
    REQUIRE(e != nullptr);
    CHECK(e->code() == mov::io::wire::ServiceErrc::invalid_parameter);
    CHECK(e->origin() == mov::io::wire::Origin::coops_metadata);
    // The four lists go out together; none is retried.
    CHECK(driver.sent().size() == 4);
  }
  SECTION("a datums.json 400 that states no refusal is HttpError 400") {
    SpecDriver<CoopsPlan> driver{[](const WireRequest& w) {
      auto c = coops_catalog(w);
      if (url_of(w.target).find("/datums.json") != std::string::npos) {
        c = Canned{
            .status = 400, .body = "Bad Request", .content_type = "text/plain"};
      }
      return c;
    }};
    const auto r = driver.run({.header = header()}, {}, at(2026, 10, 16));
    REQUIRE(not r);
    CHECK(r.error().error ==
          mov::fetch::Error{mov::fetch::HttpError{
              .status = 400, .origin = mov::io::wire::Origin::coops_metadata}});
  }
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
  const auto r = driver.run({.header = header()}, {}, at(2026, 10, 16));
  REQUIRE(r);
  CHECK(page == 3);
  CHECK(not r->value.empty());
  std::size_t series = 0;
  for (const auto& entry : r->value.entries()) {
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
  const auto r = driver.run({.header = header()}, {}, at(2026, 10, 16));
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
      CHECK(w.if_none_match == mov::fetch::EntityTag::make("W/\"old\""));
      return std::optional<Canned>{
          Canned{.body = fixture_text("io/github/latest_release.json"),
                 .etag = "W/\"new\""}};
    }};
    const auto r =
        driver.run({.etag = mov::fetch::EntityTag::make("W/\"old\"")}, {},
                   at(2026, 10, 16));
    REQUIRE(r);
    CHECK(r->value.info.tag == "v4.5.1");
    CHECK(r->value.etag == mov::fetch::EntityTag::make("W/\"new\""));
  }
  SECTION("not modified is a failed fetch the caller reads as skipped") {
    SpecDriver<Plan> driver{[](const WireRequest&) {
      return std::optional<Canned>{Canned{.status = 304, .body = ""}};
    }};
    const auto r =
        driver.run({.etag = mov::fetch::EntityTag::make("W/\"old\"")}, {},
                   at(2026, 10, 16));
    REQUIRE(not r);
    const auto* http = std::get_if<mov::fetch::HttpError>(&r.error().error);
    REQUIRE(http != nullptr);
    CHECK(http->status == 304);
  }
}

TEST_CASE(
    "a CO-OPS catalog whose every datums.json has no datums keeps "
    "the listed stations",
    "[fetch][spec][catalog]") {
  // The datums fold starts from the listed stations: "no data" for every
  // station is a catalog without tables, not NoData.
  SpecDriver<CoopsPlan> driver{[](const WireRequest& w) {
    const std::string url = url_of(w.target);
    if (url.find("datums.json") != std::string::npos) {
      return coops("error_no_data.json");
    }
    return coops_catalog(w);
  }};
  const auto r = driver.run({.header = header()}, {}, at(2026, 10, 16));
  REQUIRE(r);
  REQUIRE(not r->value.empty());
  for (const auto& entry : r->value.entries()) {
    CHECK(not entry.caps.datums.has_value());
  }
}

TEST_CASE("a catalog with a repeated station is duplicate_station_id",
          "[fetch][spec][catalog]") {
  const auto listed = mov::io::wire::ndbc::read_active_stations(
      fixture_text("io/ndbc/activestations.xml"), {});
  REQUIRE(listed);
  REQUIRE(not listed->value.empty());
  std::vector<cat::NdbcEntry> twice;
  twice.reserve(2);
  for (int i = 0; i < 2; ++i) {
    twice.push_back(cat::NdbcEntry{.station = listed->value.front().station,
                                   .caps = listed->value.front().caps});
  }
  const auto made = cat::catalog_of<core::provider::Ndbc>(
      header(), mov::io::Read<std::vector<cat::NdbcEntry>>{
                    .value = std::move(twice), .warnings = {}});
  REQUIRE(not made);
  const auto* format = std::get_if<mov::io::FormatError>(&made.error());
  REQUIRE(format != nullptr);
  CHECK(format->code == mov::io::FormatErrc::duplicate_station_id);
}
