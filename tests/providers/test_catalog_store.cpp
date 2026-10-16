// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Station catalogs (docs/providers-design.md §6.7, §7): builds over the
// FakeTransport from the recorded lists, and the store's choice between the
// snapshot and the cache, the invalid caches, the refresh, its 50 % rule and
// its atomic write.

#include <QByteArray>
#include <QString>
#include <QUrl>
#include <QUrlQuery>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <string>
#include <variant>

#include "fake_transport.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/scratch_dir.hpp"
#include "provider_test_support.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
using namespace mov::providers;
using namespace mov::providers::test;
using Ndbc = core::provider::Ndbc;
using Coops = core::provider::Coops;

QByteArray fixture_bytes(const std::string& path) {
  return QByteArray::fromStdString(
      mov::test::read_bytes(mov::test::fixture(path)));
}

FakeResponse active_stations(const HttpRequest& /*r*/) {
  return FakeResponse{.body = fixture_bytes("io/ndbc/activestations.xml"),
                      .content_type = "text/xml"};
}

/// A list of one station.
FakeResponse one_station(const HttpRequest& /*r*/) {
  return FakeResponse{.body =
                          R"(<?xml version="1.0"?><stations>)"
                          R"(<station id="41002" lat="31.743" lon="-74.955" )"
                          R"(name="S Hatteras" met="y"/></stations>)",
                      .content_type = "text/xml"};
}

FakeResponse coops_lists(const HttpRequest& r) {
  const QString type = QUrlQuery{r.url}.queryItemValue(QStringLiteral("type"));
  const auto body = [](const char* name) {
    return FakeResponse{.body = fixture_bytes(std::string{"io/coops/"} + name)};
  };
  if (type == "waterlevels") {
    return body("stations_waterlevels.json");
  }
  if (type == "met") {
    return body("stations_met.json");
  }
  if (type == "airgap") {
    return body("stations_airgap.json");
  }
  if (type == "tidepredictions") {
    return body("stations_tidepredictions.json");
  }
  if (r.url.path().contains(QStringLiteral("8729840"))) {
    return body("datums.json");
  }
  return body("datums_null.json");
}

}  // namespace

TEST_CASE("an NDBC catalog built from the active station list",
          "[providers][catalog]") {
  auto fake = fake_network(active_stations);
  CatalogProvider provider{*fake.network};
  const auto r = finish(provider.fetch<Ndbc>());
  REQUIRE(r);
  REQUIRE(*r);
  const io::NdbcCatalog& catalog = (*r)->value;
  CHECK(not catalog.empty());
  CHECK(catalog.find(station<Ndbc>("41002")) != nullptr);
  REQUIRE(catalog.header().sources.size() == 1);
  CHECK(catalog.header().sources.front().url.view() ==
        "https://www.ndbc.noaa.gov/activestations.xml");
  CHECK(fake.log->requests.front().url.host() == "www.ndbc.noaa.gov");
}

TEST_CASE("a CO-OPS catalog built from the lists and each station's datums",
          "[providers][catalog]") {
  auto fake = fake_network(coops_lists);
  CatalogProvider provider{*fake.network};
  const auto r = finish(provider.fetch<Coops>());
  REQUIRE(r);
  REQUIRE(*r);
  const auto* pensacola = (*r)->value.find(station<Coops>("8729840"));
  REQUIRE(pensacola != nullptr);
  CHECK(pensacola->caps.datums.has_value());
  CHECK((*r)->value.header().sources.size() == 4);
}

TEST_CASE("the store starts from the snapshot, or a newer valid cache",
          "[providers][catalog][store]") {
  const mov::test::ScratchDir dir;
  auto fake = fake_network(active_stations);
  CatalogStore store{*fake.network, dir.path()};

  SECTION("no cache: the snapshot") {
    const auto loaded = finish(store.load<Ndbc>());
    REQUIRE(loaded);
    REQUIRE(*loaded);
    CHECK((*loaded)->chosen.origin == io::CatalogOrigin::snapshot);
    CHECK(not(*loaded)->cache_error);
  }
  SECTION("a refresh writes the cache, which the next load takes") {
    const auto loaded = finish(store.load<Ndbc>());
    REQUIRE(loaded);
    REQUIRE(*loaded);
    const auto refreshed =
        finish(store.refresh<Ndbc>((*loaded)->chosen.catalog));
    REQUIRE(refreshed);
    REQUIRE(refreshed->catalog);
    CHECK(std::filesystem::exists(store.cache_path(core::DataSource::ndbc)));
    const auto again = finish(store.load<Ndbc>());
    REQUIRE(again);
    REQUIRE(*again);
    CHECK((*again)->chosen.origin == io::CatalogOrigin::cache);
    CHECK((*again)->chosen.catalog.size() == refreshed->catalog->size());
  }
  SECTION("a future-dated cache is reported once and ignored") {
    mov::test::write_bytes(
        store.cache_path(core::DataSource::ndbc),
        R"({"format":"metoceanviewer-stations","version":"1.0","provider":"ndbc",)"
        R"("generated":"2999-01-01T00:00:00Z","sources":[],"stations":[]})");
    const auto loaded = finish(store.load<Ndbc>());
    REQUIRE(loaded);
    REQUIRE(*loaded);
    CHECK((*loaded)->chosen.origin == io::CatalogOrigin::snapshot);
    REQUIRE((*loaded)->cache_error);
    const io::Error error =
        (*loaded)->cache_error.value_or(io::Error{mov::core::Cancelled{}});
    const auto* format = std::get_if<io::FormatError>(&error);
    REQUIRE(format != nullptr);
    CHECK(format->code == io::FormatErrc::future_dated);
  }
  SECTION("another provider's cache is invalid") {
    mov::test::write_bytes(
        store.cache_path(core::DataSource::ndbc),
        R"({"format":"metoceanviewer-stations","version":"1.0","provider":"usgs",)"
        R"("generated":"2026-10-01T00:00:00Z","sources":[],"stations":[]})");
    const auto loaded = finish(store.load<Ndbc>());
    REQUIRE(loaded);
    REQUIRE(*loaded);
    REQUIRE((*loaded)->cache_error);
    const io::Error error =
        (*loaded)->cache_error.value_or(io::Error{mov::core::Cancelled{}});
    const auto* format = std::get_if<io::FormatError>(&error);
    REQUIRE(format != nullptr);
    CHECK(format->code == io::FormatErrc::wrong_provider);
  }
}

TEST_CASE("a refresh with under half the stations is refused (§7)",
          "[providers][catalog][store]") {
  const mov::test::ScratchDir dir;
  // The current catalog: the recorded list.
  auto full = fake_network(active_stations,
                           NetworkOptions{.clock_start = at(2026, 10, 1)});
  const auto current = finish(CatalogProvider{*full.network}.fetch<Ndbc>());
  REQUIRE(current);
  REQUIRE(*current);
  REQUIRE((*current)->value.size() > 2);

  auto outage = fake_network(one_station);
  CatalogStore store{*outage.network, dir.path()};
  const auto refreshed = finish(store.refresh<Ndbc>((*current)->value));
  REQUIRE(refreshed);
  REQUIRE(not refreshed->catalog);
  const auto* refused =
      std::get_if<io::RefreshRefused>(&refreshed->catalog.error());
  REQUIRE(refused != nullptr);
  CHECK(std::holds_alternative<io::TooFewStations>(*refused));
  CHECK(not std::filesystem::exists(store.cache_path(core::DataSource::ndbc)));
}

TEST_CASE("a failed refresh keeps the catalog in use",
          "[providers][catalog][store]") {
  const mov::test::ScratchDir dir;
  auto fake = fake_network([](const HttpRequest&) {
    return FakeResponse{.status = 404, .body = "gone"};
  });
  CatalogStore store{*fake.network, dir.path()};
  const auto loaded = finish(store.load<Ndbc>());
  REQUIRE(loaded);
  REQUIRE(*loaded);
  const auto refreshed = finish(store.refresh<Ndbc>((*loaded)->chosen.catalog));
  REQUIRE(refreshed);
  REQUIRE(not refreshed->catalog);
  CHECK(
      std::holds_alternative<mov::fetch::Failure>(refreshed->catalog.error()));
  CHECK(not CatalogStore::default_cache_dir().empty());
}
