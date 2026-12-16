// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Station catalogs (docs/providers-design.md §6.7, §7): builds over the
// FakeTransport from the recorded lists, and the store's choice between the
// snapshot and the cache, the invalid caches, the refresh, its 50 % rule and
// its atomic write.

#include <QByteArray>
#include <QFuture>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QUrlQuery>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <expected>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/station.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/progress.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
using namespace mov::providers;
using namespace mov::test::providers;
using Ndbc = core::provider::Ndbc;
using Coops = core::provider::Coops;

/// The catalog a refresh compares with, shared as the app holds it.
template <class Catalog>
std::shared_ptr<const Catalog> shared(Catalog catalog) {
  return std::make_shared<const Catalog>(std::move(catalog));
}

QByteArray fixture_bytes(const std::string& path) {
  return QByteArray::fromStdString(
      mov::test::read_bytes(mov::test::fixture(path)));
}

FakeResponse active_stations(const HttpRequest& /*r*/) {
  return FakeResponse{
      .what = FakeAnswer{.body = fixture_bytes("io/ndbc/activestations.xml"),
                         .content_type = "text/xml"}};
}

/// A list of one station.
FakeResponse one_station(const HttpRequest& /*r*/) {
  return FakeResponse{
      .what = FakeAnswer{
          .body = R"(<?xml version="1.0"?><stations>)"
                  R"(<station id="41002" lat="31.743" lon="-74.955" )"
                  R"(name="S Hatteras" met="y"/></stations>)",
          .content_type = "text/xml"}};
}

/// The NDBC catalog of the recorded list, built at 2026-10-01: what a
/// refresh test starts from. The tests do not refresh the compiled-in
/// snapshot, whose content changes with every rebuild of data/stations/.
io::NdbcCatalog recorded_ndbc() {
  auto fake = fake_network(active_stations,
                           NetworkOptions{.clock_start = at(2026y / 10 / 1)});
  const auto r = finish(CatalogBuilder{*fake.network}.fetch<Ndbc>());
  REQUIRE(r);
  REQUIRE(*r);
  return (*r)->value;
}

FakeResponse coops_lists(const HttpRequest& r) {
  const QString type = QUrlQuery{r.url}.queryItemValue(QStringLiteral("type"));
  const auto body = [](const char* name) {
    return FakeResponse{
        .what =
            FakeAnswer{.body = fixture_bytes(std::string{"io/coops/"} + name)}};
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
  CatalogBuilder provider{*fake.network};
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
  CatalogBuilder provider{*fake.network};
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
    // The refresh is generated now, after the snapshot was.
    const auto refreshed =
        finish(store.refresh<Ndbc>(shared(recorded_ndbc())).settled);
    REQUIRE(refreshed);
    REQUIRE(refreshed->outcome);
    CHECK(std::filesystem::exists(store.cache_path<Ndbc>()));
    const auto again = finish(store.load<Ndbc>());
    REQUIRE(again);
    REQUIRE(*again);
    CHECK((*again)->chosen.origin == io::CatalogOrigin::cache);
    CHECK((*again)->chosen.catalog.size() ==
          refreshed->outcome->catalog->size());
  }
  SECTION("a future-dated cache is reported once and ignored") {
    mov::test::write_bytes(
        store.cache_path<Ndbc>(),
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
        store.cache_path<Ndbc>(),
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
                           NetworkOptions{.clock_start = at(2026y / 10 / 1)});
  const auto current = finish(CatalogBuilder{*full.network}.fetch<Ndbc>());
  REQUIRE(current);
  REQUIRE(*current);
  REQUIRE((*current)->value.size() > 2);

  auto outage = fake_network(one_station);
  CatalogStore store{*outage.network, dir.path()};
  const auto refreshed =
      finish(store.refresh<Ndbc>(shared((*current)->value)).settled);
  REQUIRE(refreshed);
  REQUIRE(not refreshed->outcome);
  const auto* refused =
      std::get_if<io::RefreshRefused>(&refreshed->outcome.error());
  REQUIRE(refused != nullptr);
  CHECK(std::holds_alternative<io::TooFewStations>(*refused));
  CHECK(not std::filesystem::exists(store.cache_path<Ndbc>()));
}

TEST_CASE("a failed refresh keeps the catalog in use",
          "[providers][catalog][store]") {
  const mov::test::ScratchDir dir;
  auto fake = fake_network([](const HttpRequest&) {
    return FakeResponse{.what = FakeAnswer{.status = 404, .body = "gone"}};
  });
  CatalogStore store{*fake.network, dir.path()};
  const auto loaded = finish(store.load<Ndbc>());
  REQUIRE(loaded);
  REQUIRE(*loaded);
  const auto refreshed =
      finish(store.refresh<Ndbc>(shared((*loaded)->chosen.catalog)).settled);
  REQUIRE(refreshed);
  REQUIRE(not refreshed->outcome);
  CHECK(
      std::holds_alternative<mov::fetch::Failure>(refreshed->outcome.error()));
  CHECK(not CatalogStore::default_cache_dir().empty());
}

TEST_CASE("a lenient build that lost a unit does not replace the catalog",
          "[providers][catalog][store]") {
  // The metadata API's met list is down; the other three lists
  // and the datums build a smaller catalog, which is not the whole list.
  const mov::test::ScratchDir dir;
  auto full = fake_network(coops_lists,
                           NetworkOptions{.clock_start = at(2026y / 10 / 1)});
  const auto current = finish(CatalogBuilder{*full.network}.fetch<Coops>());
  REQUIRE(current);
  REQUIRE(*current);

  auto partial = fake_network([](const HttpRequest& r) {
    if (QUrlQuery{r.url}.queryItemValue(QStringLiteral("type")) == "met") {
      return FakeResponse{.what = FakeAnswer{.status = 404, .body = "gone"}};
    }
    return coops_lists(r);
  });
  CatalogStore store{*partial.network, dir.path()};
  const auto refreshed =
      finish(store.refresh<Coops>(shared((*current)->value)).settled);
  REQUIRE(refreshed);
  REQUIRE(not refreshed->outcome);
  const auto* incomplete = std::get_if<Incomplete>(&refreshed->outcome.error());
  REQUIRE(incomplete != nullptr);
  CHECK(incomplete->failed_units.size() == 1);
  CHECK(not std::filesystem::exists(store.cache_path<Coops>()));
}

TEST_CASE("a CO-OPS refresh that lost most datum tables is refused",
          "[providers][catalog][store]") {
  const mov::test::ScratchDir dir;
  auto full = fake_network(coops_lists,
                           NetworkOptions{.clock_start = at(2026y / 10 / 1)});
  const auto current = finish(CatalogBuilder{*full.network}.fetch<Coops>());
  REQUIRE(current);
  REQUIRE(*current);
  // Every datums.json answers "no data": a complete build, every station
  // kept, no tables.
  auto no_tables = fake_network([](const HttpRequest& r) {
    if (r.url.path().contains(QStringLiteral("datums"))) {
      return FakeResponse{
          .what =
              FakeAnswer{.body = fixture_bytes("io/coops/error_no_data.json")}};
    }
    return coops_lists(r);
  });
  CatalogStore store{*no_tables.network, dir.path()};
  const auto refreshed =
      finish(store.refresh<Coops>(shared((*current)->value)).settled);
  REQUIRE(refreshed);
  REQUIRE(not refreshed->outcome);
  const auto* too_few =
      std::get_if<TooFewDatumTables>(&refreshed->outcome.error());
  REQUIRE(too_few != nullptr);
  CHECK(too_few->current >= 1);
  CHECK(too_few->refreshed == 0);
}

TEST_CASE("a refresh whose cache write fails is still the catalog to use",
          "[providers][catalog][store]") {
  // The cache directory is a file: create_directories and the write fail.
  const mov::test::ScratchDir dir;
  const std::filesystem::path blocked = dir.path() / "blocked";
  mov::test::write_bytes(blocked, "a file, not a directory");
  auto fake = fake_network(active_stations);
  CatalogStore store{*fake.network, blocked};
  const auto refreshed =
      finish(store.refresh<Ndbc>(shared(recorded_ndbc())).settled);
  REQUIRE(refreshed);
  REQUIRE(refreshed->outcome);
  CHECK(refreshed->outcome->write_error.has_value());
}

TEST_CASE("the compiled-in snapshots list stations (P10)",
          "[providers][catalog][store]") {
  // Invariants only: the counts change with every rebuild of data/stations/.
  const mov::test::ScratchDir dir;
  auto fake = fake_network(active_stations);
  const CatalogStore store{*fake.network, dir.path()};
  const auto ndbc = finish(store.load<Ndbc>());
  REQUIRE(ndbc);
  REQUIRE(*ndbc);
  CHECK((*ndbc)->chosen.origin == io::CatalogOrigin::snapshot);
  CHECK((*ndbc)->chosen.catalog.find(station<Ndbc>("41002")) != nullptr);
  const auto coops = finish(store.load<Coops>());
  REQUIRE(coops);
  REQUIRE(*coops);
  CHECK((*coops)->chosen.catalog.find(station<Coops>("8729840")) != nullptr);
  const auto usgs = finish(store.load<core::provider::Usgs>());
  REQUIRE(usgs);
  REQUIRE(*usgs);
  CHECK(not(*usgs)->chosen.catalog.empty());
}

TEST_CASE("a clock behind the snapshot's build still loads it",
          "[providers][catalog][store]") {
  // A machine whose clock is years behind (a dead RTC battery): the
  // snapshot is part of the program, not a cache a clock running ahead
  // wrote, so it is not refused as future-dated.
  const mov::test::ScratchDir dir;
  auto fake = fake_network(active_stations,
                           NetworkOptions{.clock_start = at(2020y / 1 / 1)});
  const CatalogStore store{*fake.network, dir.path()};
  const auto loaded = finish(store.load<Ndbc>());
  REQUIRE(loaded);
  REQUIRE(*loaded);
  CHECK((*loaded)->chosen.origin == io::CatalogOrigin::snapshot);
  CHECK(not(*loaded)->chosen.catalog.empty());
}

TEST_CASE("a refresh stopped during the build stops the build",
          "[providers][catalog][store][cancel]") {
  // RefreshStop::cancel cancels the build's job, which aborts the
  // exchange; the settle never runs and its future finishes cancelled.
  const mov::test::ScratchDir dir;
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; });
  CatalogStore store{*fake.network, dir.path()};
  const auto loaded = finish(store.load<Ndbc>());
  REQUIRE(loaded);
  REQUIRE(*loaded);
  CatalogRefresh<Ndbc> r =
      store.refresh<Ndbc>(shared((*loaded)->chosen.catalog));
  REQUIRE(mov::test::drive_until(
      [&] { return fake.log->count(FakeLog::Kind::started) == 1; }, 30s));
  r.stop.cancel();
  r.stop.cancel();  // holds nothing now
  REQUIRE(mov::test::drive_until(
      [&] { return fake.log->count(FakeLog::Kind::aborted) == 1; }, 30s));
  CHECK(finish(r.settled) == std::unexpected{mov::test::DriveError::canceled});
  CHECK(fake.log->live == 0);
  CHECK(not std::filesystem::exists(store.cache_path<Ndbc>()));
  RefreshStop{}.cancel();  // a default stop stops nothing
}

TEST_CASE("a refresh stopped after its build finished still settles",
          "[providers][catalog][store][cancel]") {
  // The stop reaches only the build, which has finished (the settle wrote
  // the cache): the settle on the pool is never cancelled, so the outcome
  // arrives.
  const mov::test::ScratchDir dir;
  auto fake = fake_network(active_stations);
  CatalogStore store{*fake.network, dir.path()};
  CatalogRefresh<Ndbc> r = store.refresh<Ndbc>(shared(recorded_ndbc()));
  REQUIRE(mov::test::drive_until(
      [&] { return std::filesystem::exists(store.cache_path<Ndbc>()); }, 30s));
  r.stop.cancel();
  const auto refreshed = finish(r.settled);
  REQUIRE(refreshed);
  REQUIRE(refreshed->outcome.has_value());
  CHECK(refreshed->outcome->catalog != nullptr);
  CHECK(not refreshed->outcome->write_error);
}

TEST_CASE("a refresh reports its build's progress, read-only",
          "[providers][catalog][store][progress]") {
  // Watched as RefreshStop is used: on the Network's thread, before the
  // build has answered. NDBC's build is one request.
  const mov::test::ScratchDir dir;
  auto fake = fake_network(active_stations);
  CatalogStore store{*fake.network, dir.path()};
  const CatalogRefresh<Ndbc> r = store.refresh<Ndbc>(shared(recorded_ndbc()));
  QObject context;
  std::vector<mov::fetch::Progress> seen;
  const ProgressWatch watch = r.progress.watch(
      context, [&seen](mov::fetch::Progress p) { seen.push_back(p); });
  const auto refreshed = finish(r.settled);
  REQUIRE(refreshed);
  REQUIRE(mov::test::drive_until([&] { return seen.size() == 2; }, 30s));
  CHECK(seen == std::vector<mov::fetch::Progress>{{.done = 0, .total = 1},
                                                  {.done = 1, .total = 1}});
  CHECK(r.progress.latest() == mov::fetch::Progress{.done = 1, .total = 1});
}

TEST_CASE("a refresh's catalog in use is shared, not copied",
          "[providers][catalog][store]") {
  const mov::test::ScratchDir dir;
  auto fake = fake_network(one_station);
  CatalogStore store{*fake.network, dir.path()};
  const auto current = shared(recorded_ndbc());
  const CatalogRefresh<Ndbc> r = store.refresh<Ndbc>(current);
  // The settle holds it until it is done.
  CHECK(current.use_count() == 2);
  const auto refreshed = finish(r.settled);
  REQUIRE(refreshed);
  CHECK(not refreshed->outcome.has_value());  // one station: refused
  REQUIRE(
      mov::test::drive_until([&] { return current.use_count() == 1; }, 30s));
}
