// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The station catalog specs and the update check's (docs/providers-design.md
// §6.7, §6.8, §7), against the recorded lists of tests/fixtures/io/.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/station.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/catalog.hpp"
#include "mov/fetch/spec/github.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/io/station_catalog.hpp"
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

/// A CO-OPS build that asks every station's datums.json.
cat::CoopsRequest full_sweep() {
  return {.header = header(), .datums = cat::FullSweep{}};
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
  const auto r =
      driver.run(full_sweep(), mov::fetch::test::lenient(), at(2026, 10, 16));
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
  const auto r = driver.run(full_sweep(), {}, at(2026, 10, 16));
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
    const auto r = driver.run(full_sweep(), {}, at(2026, 10, 16));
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
    const auto r = driver.run(full_sweep(), {}, at(2026, 10, 16));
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
  // 14 rows; the three without a period of record are left out (decision
  // 45), and their sites (USGS-365017076174700, USGS-365123107613412,
  // USGS-365132076175600) with them.
  CHECK(series == 11);
  CHECK(r->value.find(
            core::StationId<core::provider::Usgs>::make("USGS-365017076174700")
                .value()) == nullptr);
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
  // The undated site's rows are left out before the repeat is seen.
  CHECK(grouped.warnings == std::vector<mov::io::Warning>{
                                {.code = mov::io::WarningCode::series_skipped,
                                 .subject = "no_period",
                                 .count = 2},
                                {.code = mov::io::WarningCode::station_skipped,
                                 .subject = "no_series",
                                 .count = 1},
                                {.code = mov::io::WarningCode::station_skipped,
                                 .subject = "duplicate_series",
                                 .count = 3}});
}

TEST_CASE("USGS series without a period of record are left out (D45)",
          "[fetch][spec][catalog]") {
  // catalog_page3.json (recorded): USGS-365132076175600's only row has
  // neither begin nor end. A copy of a dated row of USGS-0204288771 under
  // another id, its dates cleared, gives a site with both kinds.
  auto parsed = cat::UsgsCatalogSpec::parse(
      {}, {.text = fixture_text("io/usgs/catalog_page3.json")}, {});
  REQUIRE(parsed);
  auto rows = std::get<mov::io::wire::usgs::CatalogPage>(parsed->value).rows;
  REQUIRE(rows.size() == 4);
  const auto dated = std::ranges::find_if(rows, [](const auto& row) {
    return row.station.value() == "USGS-0204288771";
  });
  REQUIRE(dated != rows.end());
  auto undated = *dated;
  undated.series.id =
      mov::core::usgs::TimeSeriesId::make("00000000000000000000000000000000")
          .value();
  undated.series.validity = {};
  rows.push_back(undated);

  const auto grouped = cat::group_sites(rows);
  CHECK(grouped.warnings == std::vector<mov::io::Warning>{
                                {.code = mov::io::WarningCode::series_skipped,
                                 .subject = "no_period",
                                 .count = 2},
                                {.code = mov::io::WarningCode::station_skipped,
                                 .subject = "no_series",
                                 .count = 1}});
  REQUIRE(grouped.value.size() == 3);
  for (const auto& entry : grouped.value) {
    CHECK(entry.station.id.value() != "USGS-365132076175600");
    if (entry.station.id.value() == "USGS-0204288771") {
      CHECK(entry.caps.series.size() == 1);
    }
  }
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
  const auto r = driver.run(full_sweep(), {}, at(2026, 10, 16));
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

// ---- the refresh carries the datums forward (decision 89) -------------------

namespace {

using CoopsId = core::StationId<core::provider::Coops>;

CoopsId coops_id(std::string_view id) {
  return mov::fetch::test::station<core::provider::Coops>(id);
}

/// The catalog a full sweep of the recorded lists builds: 8729840 has a
/// table, the others none (9063020's datums.json fails).
std::shared_ptr<const mov::io::CoopsCatalog> swept() {
  SpecDriver<CoopsPlan> driver{coops_catalog};
  auto r =
      driver.run(full_sweep(), mov::fetch::test::lenient(), at(2026, 10, 16));
  REQUIRE(r);
  return std::make_shared<const mov::io::CoopsCatalog>(std::move(r->value));
}

/// The catalog without one of its stations.
std::shared_ptr<const mov::io::CoopsCatalog> without(
    const mov::io::CoopsCatalog& catalog, const CoopsId& id) {
  std::vector<cat::CoopsEntry> entries;
  std::ranges::copy_if(
      catalog.entries(), std::back_inserter(entries),
      [&](const cat::CoopsEntry& e) { return e.station.id != id; });
  auto made = mov::io::CoopsCatalog::make(catalog.header(), std::move(entries));
  REQUIRE(made);
  return std::make_shared<const mov::io::CoopsCatalog>(*std::move(made));
}

/// The first day from 2026-10-17 whose refresh asks (or does not ask) the
/// station's datums.json for its table.
mov::core::Time refresh_day(const CoopsId& id, bool asks) {
  for (int day = 0; day < 60; ++day) {
    const auto t = at(2026, 10, 17) + std::chrono::days{day};
    if (cat::refreshes_datums(id, t) == asks) {
      return t;
    }
  }
  FAIL("no such day in 60");
  return {};
}

cat::CoopsRequest refresh_at(
    mov::core::Time t, std::shared_ptr<const mov::io::CoopsCatalog> current) {
  return {.header = {.generated = t, .sources = {}},
          .datums = cat::CarryForward{std::move(current)}};
}

/// The distinct requests sent (a 500 is retried), and those of them that
/// are a datums.json.
std::set<std::string> distinct(const std::vector<std::string>& sent) {
  return {sent.begin(), sent.end()};
}

std::size_t datums_sent(const std::vector<std::string>& sent) {
  return static_cast<std::size_t>(
      std::ranges::count_if(distinct(sent), [](const std::string& url) {
        return url.find("/datums.json") != std::string::npos;
      }));
}

bool asked(const std::vector<std::string>& sent, std::string_view id) {
  return std::ranges::any_of(sent, [&](const std::string& url) {
    return url.find("/stations/" + std::string{id} + "/datums.json") !=
           std::string::npos;
  });
}

}  // namespace

TEST_CASE("a station's datum slice and a refresh's slice",
          "[fetch][spec][catalog][decision-89]") {
  // FNV-1a of the id: fixed, so every machine asks the same stations.
  STATIC_REQUIRE(cat::datum_slices == 6);
  CHECK(cat::datum_slice(coops_id("8729840")) < cat::datum_slices);
  CHECK(cat::datum_slice(coops_id("8729840")) ==
        cat::datum_slice(coops_id("8729840")));
  // One slice per UTC day: the time of day does not matter.
  CHECK(cat::refresh_slice(at(2026, 10, 17)) ==
        cat::refresh_slice(at(2026, 10, 17, 23, 59)));
  // Refreshes a day apart, or 30 days apart (the staleness age), come
  // round every slice.
  for (const int step : {1, 30, 31}) {
    std::set<std::uint32_t> seen;
    for (int n = 0; n < 12; ++n) {
      seen.insert(
          cat::refresh_slice(at(2026, 10, 17) + std::chrono::days{n * step}));
    }
    CHECK(seen.size() == cat::datum_slices);
  }
  // A station with a table is asked exactly when the slices agree.
  const auto t = at(2026, 10, 17);
  CHECK(cat::refreshes_datums(coops_id("8729840"), t) ==
        (cat::datum_slice(coops_id("8729840")) == cat::refresh_slice(t)));
}

TEST_CASE(
    "a refresh asks the datums.json of new stations, those without a "
    "table and its slice only",
    "[fetch][spec][catalog][decision-89]") {
  const auto current = swept();
  const auto pensacola = coops_id("8729840");
  REQUIRE(current->find(pensacola)->caps.datums.has_value());
  // San Luis Pass is new to the catalog the refresh carries forward.
  const auto carried = without(*current, coops_id("8771972"));
  const std::size_t tableless = static_cast<std::size_t>(std::ranges::count_if(
      carried->entries(),
      [](const cat::CoopsEntry& e) { return not e.caps.datums.has_value(); }));

  SECTION("Pensacola's table is not of the refresh's slice: carried") {
    SpecDriver<CoopsPlan> driver{coops_catalog};
    const auto r =
        driver.run(refresh_at(refresh_day(pensacola, false), carried),
                   mov::fetch::test::lenient(), at(2026, 10, 17));
    REQUIRE(r);
    // 4 lists + the new station + those without a table.
    CHECK(distinct(driver.sent()).size() == 4 + 1 + tableless);
    CHECK(datums_sent(driver.sent()) == 1 + tableless);
    CHECK(not asked(driver.sent(), "8729840"));
    CHECK(asked(driver.sent(), "8771972"));
    CHECK(r->value.find(pensacola)->caps == current->find(pensacola)->caps);
    CHECK(r->value.size() == current->size());
  }
  SECTION("of the slice: asked again") {
    SpecDriver<CoopsPlan> driver{coops_catalog};
    const auto r = driver.run(refresh_at(refresh_day(pensacola, true), carried),
                              mov::fetch::test::lenient(), at(2026, 10, 17));
    REQUIRE(r);
    CHECK(distinct(driver.sent()).size() == 4 + 1 + tableless + 1);
    CHECK(asked(driver.sent(), "8729840"));
    CHECK(r->value.find(pensacola)->caps.datums ==
          current->find(pensacola)->caps.datums);
  }
}

TEST_CASE("a refresh's failed datums.json keeps the station's table",
          "[fetch][spec][catalog][decision-89]") {
  const auto current = swept();
  const auto pensacola = coops_id("8729840");
  SpecDriver<CoopsPlan> driver{[](const WireRequest& w) {
    if (url_of(w.target).find("/stations/8729840/datums.json") !=
        std::string::npos) {
      return std::optional<Canned>{Canned{.status = 500, .body = "down"}};
    }
    return coops_catalog(w);
  }};
  const auto r = driver.run(refresh_at(refresh_day(pensacola, true), current),
                            mov::fetch::test::lenient(), at(2026, 10, 17));
  REQUIRE(r);
  CHECK(asked(driver.sent(), "8729840"));
  REQUIRE(r->value.find(pensacola)->caps.datums.has_value());
  CHECK(r->value.find(pensacola)->caps == current->find(pensacola)->caps);
  // The lost unit is the station's datums.json, not a list.
  const auto lost = mov::fetch::lost_units(r->trail);
  REQUIRE(not lost.empty());
  CHECK(std::ranges::all_of(lost, [](const mov::fetch::UnitLabel& u) {
    return std::holds_alternative<mov::fetch::DatumsPart>(u);
  }));
  // A new station whose datums.json fails has none.
  SpecDriver<CoopsPlan> fresh{[](const WireRequest& w) {
    if (url_of(w.target).find("/datums.json") != std::string::npos) {
      return std::optional<Canned>{Canned{.status = 500, .body = "down"}};
    }
    return coops_catalog(w);
  }};
  const auto r2 =
      fresh.run(refresh_at(at(2026, 10, 17), without(*current, pensacola)),
                mov::fetch::test::lenient(), at(2026, 10, 17));
  REQUIRE(r2);  // every datums.json lost: still the listed stations
  REQUIRE(r2->value.find(pensacola) != nullptr);
  CHECK(not r2->value.find(pensacola)->caps.datums.has_value());
}

TEST_CASE("a refresh that lost a station list asks no datums.json",
          "[fetch][spec][catalog][decision-89]") {
  SpecDriver<CoopsPlan> driver{[](const WireRequest& w) {
    if (query_value(url_of(w.target), "type") == "met") {
      return std::optional<Canned>{Canned{.status = 404, .body = "gone"}};
    }
    return coops_catalog(w);
  }};
  const auto r = driver.run(refresh_at(at(2026, 10, 17), swept()),
                            mov::fetch::test::lenient(), at(2026, 10, 17));
  REQUIRE(r);
  CHECK(datums_sent(driver.sent()) == 0);
  const auto lost = mov::fetch::lost_units(r->trail);
  CHECK(lost == std::vector<mov::fetch::UnitLabel>{
                    mov::fetch::CatalogPart{.index = 1}});
}

TEST_CASE("a CO-OPS station list of no station is lost",
          "[fetch][spec][catalog][decision-89]") {
  for (const std::string_view body :
       {std::string_view{R"({"count":0,"stations":[]})"}, std::string_view{}}) {
    SpecDriver<CoopsPlan> driver{[body](const WireRequest& w) {
      if (query_value(url_of(w.target), "type") == "airgap") {
        return body.empty()
                   ? coops("error_no_data.json")
                   : std::optional<Canned>{Canned{.body = std::string{body}}};
      }
      return coops_catalog(w);
    }};
    const auto r =
        driver.run(full_sweep(), mov::fetch::test::lenient(), at(2026, 10, 16));
    REQUIRE(r);
    // The air-gap list (and 9063020's datums.json, a 500).
    auto lost = mov::fetch::lost_units(r->trail);
    std::erase_if(lost, [](const mov::fetch::UnitLabel& u) {
      return std::holds_alternative<mov::fetch::DatumsPart>(u);
    });
    CHECK(lost == std::vector<mov::fetch::UnitLabel>{
                      mov::fetch::CatalogPart{.index = 2}});
  }
}
