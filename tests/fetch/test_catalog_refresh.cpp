// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The CO-OPS catalog refresh's datums (decision 89, docs/providers-design.md
// §6.7): which datums.json a refresh asks, what a lost one keeps, and a
// lost station list; against the recorded lists of tests/fixtures/io/.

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
#include "mov/fetch/spec/plan.hpp"
#include "mov/io/station_catalog.hpp"
#include "spec_driver.hpp"
#include "spec_test_support.hpp"

namespace {

namespace core = mov::core;
namespace cat = mov::fetch::catalog;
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

cat::CoopsRequest full_sweep() {
  return {.header = {.generated = at(2026, 10, 16), .sources = {}},
          .datums = cat::FullSweep{}};
}

std::optional<Canned> coops(std::string_view name) {
  return Canned{.body = fixture_text("io/coops/" + std::string{name})};
}

/// The recorded lists; 8729840's datums.json has a table, 9063020's
/// fails (500), the others have none.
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
