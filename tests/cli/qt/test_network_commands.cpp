// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// `fetch` and `stations` end to end in-process: the runner over a
// FakeTransport replaying the providers' cassettes (no network), the exit
// codes, the outputs and what an interrupt or a failure leaves behind
// (docs/providers-design.md section 9, docs/cli.md).

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <new>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "mov/cli/qt/runner.hpp"
#include "mov/cli/series_output.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/file_text.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/providers/cassette.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/scratch_dir.hpp"
#include "qt_cli_harness.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace cu = core::usgs;
using core::provider::Coops;
using core::provider::Usgs;
using mov::cli::test::FakeAnswer;
using mov::cli::test::FakeResponse;
using mov::cli::test::Hang;
using mov::cli::test::QtCli;
using mov::providers::HttpRequest;
using mov::test::providers::Cassette;

core::Time utc(std::string_view text) {
  return core::parse_utc_datetime(text).value();
}

void spit(const std::filesystem::path& path, std::string_view text) {
  std::ofstream out{path, std::ios::binary};
  out << text;
}

QByteArray fixture_bytes(const std::string& path) {
  return QByteArray::fromStdString(
      mov::test::file_text(mov::test::fixture(path)));
}

std::string coops_catalog() {
  return mov::test::fixture("io/station_catalog/coops_lists.json").string();
}

/// The fixture catalog with a second station like Pensacola (8729841).
std::filesystem::path two_pensacolas(const std::filesystem::path& dir) {
  auto read =
      io::read_station_catalog(coops_catalog(), utc("2026-10-16T00:00:00Z"), {})
          .and_then([](io::Read<io::StationCatalog> r) {
            return io::catalog_of<Coops>(std::move(r));
          });
  REQUIRE(read);
  const auto& catalog = read->value;
  std::vector<io::CatalogEntry<Coops>> entries{catalog.entries().begin(),
                                               catalog.entries().end()};
  auto twin = *catalog.find(core::StationId<Coops>::make("8729840").value());
  twin.station.id = core::StationId<Coops>::make("8729841").value();
  entries.push_back(twin);
  const auto path = dir / "two.json";
  REQUIRE(io::write_station_catalog(
      path, io::StationCatalog{
                io::Catalog<Coops>::make(catalog.header(), entries).value()}));
  return path;
}

/// A USGS catalog of USGS-01646500 with its discharge series (the
/// usgs_continuous cassette's site), and of a twin of it per further id.
std::filesystem::path potomac(
    const std::filesystem::path& dir,
    std::initializer_list<std::string_view> twins = {}) {
  const cu::SeriesInfo discharge{
      .id = cu::TimeSeriesId::make("66a4e3fb8abe42fcb0942b5c0fe98f68").value(),
      .parameter = cu::ParameterCode::make("00060").value(),
      .statistic = cu::StatisticId::instantaneous(),
      .parameter_name = "Discharge",
      .primary = true,
      .unit = core::parse_unit("ft^3/s"),
      .validity = {},
      .sublocation = std::nullopt,
      .description = {}};
  const io::CatalogEntry<Usgs> entry{
      .station =
          core::GaugeStation<Usgs>{
              .id = core::StationId<Usgs>::make("USGS-01646500").value(),
              .name = core::StationText::make("Potomac River near Wash, DC")
                          .value(),
              .location =
                  core::Location::make({.lat = 38.9497, .lon = -77.1275})
                      .value(),
              .validity = {}},
      .caps = core::Capabilities<Usgs>{
          .series = cu::SeriesSet::make({discharge}).value()}};
  std::vector<io::CatalogEntry<Usgs>> entries{entry};
  for (const std::string_view id : twins) {
    entries.push_back(entry);
    entries.back().station.id = core::StationId<Usgs>::make(id).value();
  }
  const auto path = dir / "usgs.json";
  REQUIRE(io::write_station_catalog(
      path, io::StationCatalog{
                io::Catalog<Usgs>::make(
                    io::CatalogHeader{.generated = utc("2026-10-15T00:00:00Z"),
                                      .sources = {}},
                    entries)
                    .value()}));
  return path;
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

FakeResponse active_stations(const HttpRequest& /*r*/) {
  return FakeResponse{
      .what = FakeAnswer{.body = fixture_bytes("io/ndbc/activestations.xml"),
                         .content_type = "text/xml"}};
}

const std::vector<std::string> pensacola_hour{
    "fetch",     "coops",
    "--station", "8729840",
    "--product", "water_level",
    "--datum",   "MSL",
    "--start",   "2026-10-01T00:00:00Z",
    "--end",     "2026-10-01T01:00:00Z"};

std::vector<std::string> with(std::vector<std::string> head,
                              std::initializer_list<std::string> tail) {
  head.insert(head.end(), tail);
  return head;
}

}  // namespace

TEST_CASE("fetch coops: a water level to CSV", "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto cassette = Cassette::load("coops_water_level");
  const auto out = dir.path() / "pensacola.csv";
  const auto r = QtCli{cassette.script(), dir.path()}.run(
      with(pensacola_hour, {"--catalog", coops_catalog(), "-o", out.string()}));
  INFO(r.err);
  CHECK(r.code == 0);
  // The recording's quality flags are warnings (each with its station).
  CHECK(r.err.find("error") == std::string::npos);
  CHECK(r.err.find("warning: station 8729840: ") != std::string::npos);
  CHECK(cassette.unmatched().empty());
  const std::string csv = mov::test::file_text(out);
  CHECK(csv.starts_with("station_id,station_name,time_utc,quantity,value"));
  CHECK(csv.find("8729840,Pensacola,2026-10-01T00:54:00.000Z,water_level,") !=
        std::string::npos);
}

TEST_CASE("fetch coops: JSON to standard output", "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto cassette = Cassette::load("coops_water_level");
  const auto r = QtCli{cassette.script(), dir.path()}.run(
      with(pensacola_hour,
           {"--catalog", coops_catalog(), "-o", "-", "--format", "json"}));
  INFO(r.err);
  CHECK(r.code == 0);
  CHECK(r.out.find("\"8729840\"") != std::string::npos);
}

TEST_CASE("fetch: a strict failure leaves the target as it was",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto out = dir.path() / "kept.csv";
  spit(out, "old\n");
  const auto r = QtCli{[](const HttpRequest&) {
                         return FakeResponse{.what = FakeAnswer{.status = 404}};
                       },
                       dir.path()}
                     .run(with(pensacola_hour, {"--catalog", coops_catalog(),
                                                "-o", out.string()}));
  CHECK(r.code == 1);
  CHECK(r.err.find("metocean-data: error: station 8729840: ") !=
        std::string::npos);
  CHECK(mov::test::file_text(out) == "old\n");
}

TEST_CASE("fetch --partial: what succeeded is written, exit 4",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto catalog = two_pensacolas(dir.path());
  // A fresh cassette per run: each answers its exchange once.
  const auto script = [] {
    return [answer = Cassette::load("coops_water_level").script()](
               const HttpRequest& r) {
      if (r.url.toString().contains(QStringLiteral("8729841"))) {
        return FakeResponse{.what = FakeAnswer{.status = 404}};
      }
      return answer(r);
    };
  };
  const auto out = dir.path() / "partial.csv";
  const std::vector<std::string> args{"fetch",     "coops",
                                      "--station", "8729840,8729841",
                                      "--product", "water_level",
                                      "--datum",   "MSL",
                                      "--start",   "2026-10-01T00:00:00Z",
                                      "--end",     "2026-10-01T01:00:00Z",
                                      "--catalog", catalog.string(),
                                      "-o",        out.string()};
  const auto strict = QtCli{script(), dir.path()}.run(args);
  CHECK(strict.code == 1);
  CHECK(not std::filesystem::exists(out));

  const auto partial =
      QtCli{script(), dir.path()}.run(with(args, {"--partial"}));
  INFO(partial.err);
  CHECK(partial.code == 4);
  CHECK(partial.err.find("warning: station 8729841") != std::string::npos);
  const std::string csv = mov::test::file_text(out);
  CHECK(csv.find("8729840") != std::string::npos);
  CHECK(csv.find("8729841") == std::string::npos);
}

TEST_CASE("fetch: the stations of an area that do not offer it are left out",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto r =
      QtCli{[](const HttpRequest&) {
              return FakeResponse{.what = FakeAnswer{.status = 500}};
            },
            dir.path()}
          .run({"fetch", "coops", "--bbox", "-180,-90,180,90", "--product",
                "salinity", "--interval", "6m", "--start",
                "2026-10-01T00:00:00Z", "--end", "2026-10-02T00:00:00Z",
                "--catalog", coops_catalog(), "-o", "-", "--format", "csv"});
  // Seavey Island has salinity: the others are left out with one warning,
  // split by station type (decision 90).
  CHECK(r.code == 1);  // its request fails (500 from the script)
  CHECK(r.err.find("10 station(s) of the area do not offer the request and "
                   "were left out (by --type: water_level 5, met 2, air_gap "
                   "1, predictions 2)") != std::string::npos);
  CHECK(not r.log->requests.empty());
}

TEST_CASE("fetch --type: an area's candidates are of those types",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto r = QtCli{[](const HttpRequest&) {
                         return FakeResponse{.what = FakeAnswer{.status = 500}};
                       },
                       dir.path()}
                     .run({"fetch",      "coops",
                           "--bbox",     "-180,-90,180,90",
                           "--type",     "predictions",
                           "--product",  "salinity",
                           "--interval", "6m",
                           "--start",    "2026-10-01T00:00:00Z",
                           "--end",      "2026-10-02T00:00:00Z",
                           "--catalog",  coops_catalog(),
                           "-o",         "-",
                           "--format",   "csv"});
  // The two prediction-only stations serve no salinity: none is left.
  CHECK(r.code == 3);
  CHECK(r.err.find("2 station(s) of the area do not offer the request and "
                   "were left out (by --type: predictions 2)") !=
        std::string::npos);
  CHECK(r.log->requests.empty());
}

TEST_CASE("fetch: no station of the area offers it, exit 3",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto none =
      QtCli{[](const HttpRequest&) {
              return FakeResponse{.what = FakeAnswer{.status = 500}};
            },
            dir.path()}
          .run({"fetch", "coops", "--bbox", "-100,20,-80,32", "--product",
                "salinity", "--start", "2026-10-01T00:00:00Z", "--end",
                "2026-10-02T00:00:00Z", "--catalog", coops_catalog(), "-o", "-",
                "--format", "csv"});
  CHECK(none.code == 3);
  CHECK(none.log->requests.empty());
}

TEST_CASE("fetch: --stations-file and --near select from the catalog",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto file = dir.path() / "ids.txt";
  spit(file, "# Pensacola\n8729840\n");
  const auto from_file =
      QtCli{Cassette::load("coops_water_level").script(), dir.path()}.run(
          {"fetch", "coops", "--stations-file", file.string(), "--product",
           "water_level", "--datum", "MSL", "--start", "2026-10-01T00:00:00Z",
           "--end", "2026-10-01T01:00:00Z", "--catalog", coops_catalog(), "-o",
           "-", "--format", "csv"});
  INFO(from_file.err);
  CHECK(from_file.code == 0);
  CHECK(from_file.out.find("8729840,Pensacola,") != std::string::npos);

  const auto near =
      QtCli{Cassette::load("coops_water_level").script(), dir.path()}.run(
          {"fetch", "coops", "--near", "-87.2,30.4,50", "--product",
           "water_level", "--datum", "MSL", "--start", "2026-10-01T00:00:00Z",
           "--end", "2026-10-01T01:00:00Z", "--catalog", coops_catalog(), "-o",
           "-", "--format", "csv"});
  INFO(near.err);
  CHECK(near.code == 0);
  CHECK(near.out.find("8729840,Pensacola,") != std::string::npos);

  spit(file, "8729840\n8729840\n");
  const auto repeated =
      QtCli{[](const HttpRequest&) { return FakeResponse{}; }, dir.path()}.run(
          {"stations", "list", "--provider", "coops", "--stations-file",
           file.string(), "--catalog", coops_catalog()});
  CHECK(repeated.code == 2);
  CHECK(repeated.err.find("line 2 names a station given before") !=
        std::string::npos);
  CHECK(repeated.err.find("stations --help") != std::string::npos);
}

TEST_CASE("fetch: a named station must be listed and offer it, exit 2",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto never = [](const HttpRequest&) { return FakeResponse{}; };
  const auto missing = QtCli{never, dir.path()}.run(
      {"fetch", "coops", "--station", "1234567", "--product", "air_gap",
       "--start", "2026-10-01T00:00:00Z", "--end", "2026-10-02T00:00:00Z",
       "--catalog", coops_catalog(), "-o", "-", "--format", "csv"});
  CHECK(missing.code == 2);
  CHECK(missing.err.find("is not in the catalog") != std::string::npos);
  CHECK(missing.log->requests.empty());
  const auto buffalo = QtCli{never, dir.path()}.run(
      {"fetch", "coops", "--station", "9063020", "--product", "water_level",
       "--datum", "MSL", "--start", "2026-10-01T00:00:00Z", "--end",
       "2026-10-02T00:00:00Z", "--catalog", coops_catalog(), "-o", "-",
       "--format", "csv"});
  CHECK(buffalo.code == 2);
  CHECK(
      buffalo.err.find("does not serve this datum (it serves stnd, igld85)") !=
      std::string::npos);
}

TEST_CASE("fetch: the memory bound is checked before the network",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto r =
      QtCli{[](const HttpRequest&) { return FakeResponse{}; }, dir.path()}.run(
          with(pensacola_hour, {"--catalog", coops_catalog(), "-o", "-",
                                "--format", "csv", "--max-samples", "5"}));
  CHECK(r.code == 2);
  CHECK(r.err.find("--max-samples") != std::string::npos);
  CHECK(r.log->requests.empty());
}

TEST_CASE("fetch --dry-run: the planned requests, nothing sent",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto r =
      QtCli{[](const HttpRequest&) { return FakeResponse{}; }, dir.path()}.run(
          with(pensacola_hour, {"--catalog", coops_catalog(), "--dry-run"}));
  INFO(r.err);
  CHECK(r.code == 0);
  CHECK(r.log->requests.empty());
  CHECK(r.out.find("8729840 https://api.tidesandcurrents.noaa.gov/api/prod/"
                   "datagetter?product=water_level") != std::string::npos);
}

TEST_CASE("fetch: an interrupt ends the run with 130, nothing written",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto out = dir.path() / "never.csv";
  const auto r =
      QtCli{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
            dir.path()}
          .interrupt_after(1)
          .settle_exchanges()
          .run(with(pensacola_hour,
                    {"--catalog", coops_catalog(), "-o", out.string()}));
  CHECK(r.code == 130);
  CHECK(not std::filesystem::exists(out));
  CHECK(r.log->count(mov::test::providers::FakeLog::Kind::aborted) == 1);
  // The interrupt itself cancelled the fetch (KeptChain::cancel), not the
  // runner's teardown: before the fix, a pending chain was not isValid()
  // and was never cancelled.
  CHECK(r.live_after_run == 0);
}

TEST_CASE("fetch usgs: instantaneous discharge", "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto cassette = Cassette::load("usgs_continuous");
  const auto r = QtCli{cassette.script(), dir.path()}.run(
      {"fetch", "usgs", "--station", "USGS-01646500", "--parameter", "00060",
       "--start", "2026-10-01T00:00:00Z", "--end", "2026-10-01T02:00:00Z",
       "--catalog", potomac(dir.path()).string(), "-o", "-", "--format",
       "csv"});
  INFO(r.err);
  CHECK(r.code == 0);
  CHECK(cassette.unmatched().empty());
  CHECK(r.out.find("USGS-01646500") != std::string::npos);
}

TEST_CASE("fetch usgs: the key is refused by the recorder",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto r =
      QtCli{[](const HttpRequest&) { return FakeResponse{}; }, dir.path()}
          .env_key("secret-key-value")
          .run({"fetch", "usgs", "--station", "USGS-01646500", "--parameter",
                "00060", "--start", "2026-10-01T00:00:00Z", "--end",
                "2026-10-01T02:00:00Z", "--catalog",
                potomac(dir.path()).string(), "-o", "-", "--format", "csv",
                "--record-cassette", (dir.path() / "rec").string()});
  CHECK(r.code == 2);
  CHECK(r.err.find("--record-cassette") != std::string::npos);
  CHECK(r.err.find("secret-key-value") == std::string::npos);
  CHECK(r.log == nullptr);  // no transport was made
}

TEST_CASE("fetch usgs: the key goes to the transport, never to the output",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto r =
      QtCli{[](const HttpRequest&) { return FakeResponse{}; }, dir.path()}
          .env_key("secret-key-value")
          .run({"fetch", "usgs", "--station", "USGS-01646500", "--parameter",
                "00060", "--start", "2026-10-01T00:00:00Z", "--end",
                "2026-10-01T02:00:00Z", "--catalog",
                potomac(dir.path()).string(), "--dry-run"});
  CHECK(r.code == 0);
  CHECK(r.out.find("X-Api-Key: (redacted)") != std::string::npos);
  CHECK(r.out.find("secret-key-value") == std::string::npos);
}

TEST_CASE("stations build, then fetch ndbc from that catalog",
          "[cli][qt][stations]") {
  const mov::test::ScratchDir dir;
  const auto catalog = dir.path() / "ndbc.json";
  // One clock for both runs: the catalog is not dated after the fetch.
  const auto clock = utc("2026-10-16T06:00:00Z");
  const auto built = QtCli{active_stations, dir.path()}
                         .options({.clock_start = clock})
                         .run({"stations", "build", "--provider", "ndbc", "-o",
                               catalog.string()});
  INFO(built.err);
  REQUIRE(built.code == 0);
  CHECK(mov::test::file_text(catalog).find("\"id\":\"41002\"") !=
        std::string::npos);

  const auto cassette = Cassette::load("ndbc_latest_month");
  const auto r = QtCli{cassette.script(), dir.path()}
                     .options({.clock_start = clock})
                     .run({"fetch", "ndbc", "--station", "41002", "--column",
                           "WSPD,PRES", "--start", "2026-09-30T22:00:00Z",
                           "--end", "2026-10-01T02:00:00Z", "--catalog",
                           catalog.string(), "-o", "-", "--format", "csv"});
  INFO(r.err);
  CHECK(r.code == 0);
  CHECK(r.out.find("41002") != std::string::npos);
  CHECK(r.out.find("wind_speed") != std::string::npos);
  CHECK(r.out.find("wave_height") == std::string::npos);
}

TEST_CASE("stations build coops: the snapshot format, to standard output",
          "[cli][qt][stations]") {
  const mov::test::ScratchDir dir;
  const auto r = QtCli{coops_lists, dir.path()}.run(
      {"stations", "build", "--provider", "coops", "-o", "-"});
  INFO(r.err);
  CHECK(r.code == 0);
  CHECK(r.out.starts_with(
      R"({"format":"metoceanviewer-stations","version":"1.1","provider":"noaa_coops")"));
  const auto back =
      io::parse_station_catalog(r.out, utc("2099-01-01T00:00:00Z"), {});
  REQUIRE(back);
  const auto& built = std::get<io::Catalog<Coops>>(back->value);
  CHECK(built.find(core::StationId<Coops>::make("8729840").value()) != nullptr);
  // A harmonic prediction station in no other list is a catalog station,
  // and its datums.json is fetched like a gauge's (decision 70).
  CHECK(built.find(core::StationId<Coops>::make("8769858").value()) != nullptr);
  REQUIRE(r.log != nullptr);
  const auto urls = r.log->urls();
  CHECK(std::ranges::any_of(urls, [](const QString& url) {
    return url.contains(QStringLiteral("/stations/8769858/datums.json"));
  }));
  // A subordinate one is not, and nothing is fetched for it.
  CHECK(built.find(core::StationId<Coops>::make("1610367").value()) == nullptr);
  CHECK(std::ranges::none_of(urls, [](const QString& url) {
    return url.contains(QStringLiteral("/stations/1610367/"));
  }));
}

TEST_CASE("stations build: a failed list fails the build unless --partial",
          "[cli][qt][stations]") {
  const mov::test::ScratchDir dir;
  const auto script = [](const HttpRequest& r) {
    if (QUrlQuery{r.url}.queryItemValue(QStringLiteral("type")) == "airgap") {
      return FakeResponse{.what = FakeAnswer{.status = 404}};
    }
    return coops_lists(r);
  };
  const auto out = dir.path() / "coops.json";
  const auto strict = QtCli{script, dir.path()}.run(
      {"stations", "build", "--provider", "coops", "-o", out.string()});
  CHECK(strict.code == 1);
  CHECK(strict.err.find("the noaa_coops station lists: ") != std::string::npos);
  CHECK(not std::filesystem::exists(out));
  const auto partial =
      QtCli{script, dir.path()}.run({"stations", "build", "--provider", "coops",
                                     "-o", out.string(), "--partial"});
  CHECK(partial.code == 4);
  CHECK(std::filesystem::exists(out));
}

TEST_CASE("stations list and show", "[cli][qt][stations]") {
  const mov::test::ScratchDir dir;
  const auto never = [](const HttpRequest&) { return FakeResponse{}; };
  const auto list = QtCli{never, dir.path()}.run(
      {"stations", "list", "--provider", "coops", "--catalog", coops_catalog(),
       "--bbox", "-90,25,-80,31", "--format", "csv"});
  CHECK(list.code == 0);
  CHECK(list.out ==
        "id,name,latitude,longitude,types\n"
        "8729840,Pensacola,30.404400,-87.211200,"
        "\"noaa_coops.water_level,noaa_coops.met\"\n");
  // --type keeps the stations of any of the types; none is exit 3.
  const auto predictions = QtCli{never, dir.path()}.run(
      {"stations", "list", "--provider", "coops", "--catalog", coops_catalog(),
       "--type", "predictions", "--format", "csv"});
  CHECK(predictions.code == 0);
  CHECK(predictions.out ==
        "id,name,latitude,longitude,types\n"
        "1612340,HONOLULU,21.303333,-157.864528,noaa_coops.predictions\n"
        "8769858,East Sabine Lake,29.812700,-93.862100,"
        "noaa_coops.predictions\n");
  const auto none = QtCli{never, dir.path()}.run(
      {"stations", "list", "--provider", "coops", "--catalog", coops_catalog(),
       "--bbox", "-90,25,-80,31", "--type", "air_gap"});
  CHECK(none.code == 3);
  CHECK(none.out.empty());
  // An explicit --station that --type rules out says so on standard error.
  const auto ruled_out = QtCli{never, dir.path()}.run(
      {"stations", "list", "--provider", "coops", "--catalog", coops_catalog(),
       "--station", "8729840", "--type", "air_gap,predictions"});
  CHECK(ruled_out.code == 3);
  CHECK(ruled_out.out.empty());
  CHECK(ruled_out.err ==
        "metocean-data: warning: no station selected is of --type "
        "noaa_coops.air_gap,noaa_coops.predictions\n");
  const auto show = QtCli{never, dir.path()}.run(
      {"stations", "show", "--provider", "coops", "--catalog", coops_catalog(),
       "--station", "8729840"});
  CHECK(show.code == 0);
  CHECK(show.out.find("name:     Pensacola") != std::string::npos);
  const auto unknown = QtCli{never, dir.path()}.run(
      {"stations", "show", "--provider", "coops", "--catalog", coops_catalog(),
       "--station", "1234567"});
  CHECK(unknown.code == 2);
  // The compiled-in snapshot is the default catalog.
  const auto snapshot =
      QtCli{never, dir.path()}.run({"stations", "list", "--provider", "ndbc"});
  CHECK(snapshot.code == 0);
  CHECK(snapshot.out.find("41002 ") != std::string::npos);
}

TEST_CASE("--record-cassette: what the tests replay", "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto cassette = Cassette::load("coops_water_level");
  const auto recorded = dir.path() / "recorded_coops";
  const auto r = QtCli{cassette.script(), dir.path()}.run(
      with(pensacola_hour, {"--catalog", coops_catalog(), "-o", "-", "--format",
                            "csv", "--record-cassette", recorded.string()}));
  INFO(r.err);
  REQUIRE(r.code == 0);
  const QJsonObject root =
      QJsonDocument::fromJson(QByteArray::fromStdString(mov::test::file_text(
                                  recorded / "exchanges.json")))
          .object();
  const QJsonArray exchanges = root.value("exchanges").toArray();
  REQUIRE(exchanges.size() == 1);
  const QJsonObject e = exchanges.at(0).toObject();
  CHECK(e.value("url").toString() == r.log->urls().front());
  CHECK(e.value("status").toInt() == 200);
  // bodyN-<16 hex digits of the body's FNV-1a>.json
  const std::string body = e.value("body").toString().toStdString();
  constexpr std::string_view dir_prefix{"providers/cassettes/recorded_coops/"};
  REQUIRE(body.starts_with(dir_prefix));
  const std::string file = body.substr(dir_prefix.size());
  CHECK(file.starts_with("body1-"));
  CHECK(file.size() == std::string_view{"body1-0123456789abcdef.json"}.size());
  CHECK(file.ends_with(".json"));
  CHECK(mov::test::file_text(recorded / file) ==
        mov::test::file_text(mov::test::fixture(
            "providers/cassettes/coops_water_level/body1.json")));
}

TEST_CASE("fetch: an interrupt before the start is not lost",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto out = dir.path() / "never.csv";
  const auto r =
      QtCli{[](const HttpRequest&) { return FakeResponse{}; }, dir.path()}
          .interrupted_before_start()
          .run(with(pensacola_hour,
                    {"--catalog", coops_catalog(), "-o", out.string()}));
  CHECK(r.code == 130);
  CHECK(not std::filesystem::exists(out));
  CHECK(r.log == nullptr);  // no transport was made
}

TEST_CASE("fetch: stations whose fetch ends at once", "[cli][qt][fetch]") {
  // A plan past the unit limit (a century of 1-minute water levels): each
  // job ends inside begin(), so each continuation runs as it is attached.
  // The run still ends, once, and sends nothing.
  const mov::test::ScratchDir dir;
  const auto catalog = two_pensacolas(dir.path());
  const std::vector<std::string> args{"fetch",
                                      "coops",
                                      "--station",
                                      "8729840,8729841",
                                      "--product",
                                      "water_level",
                                      "--interval",
                                      "1m",
                                      "--datum",
                                      "MSL",
                                      "--start",
                                      "1900-01-01T00:00:00Z",
                                      "--end",
                                      "2026-01-01T00:00:00Z",
                                      "--catalog",
                                      catalog.string(),
                                      "-o",
                                      "-",
                                      "--format",
                                      "csv",
                                      "--max-samples",
                                      "1000000000"};
  const auto never = [](const HttpRequest&) { return FakeResponse{}; };
  const mov::providers::NetworkOptions clock{.clock_start =
                                                 utc("2026-10-16T00:00:00Z")};
  const auto strict = QtCli{never, dir.path()}.options(clock).run(args);
  INFO(strict.err);
  CHECK((strict.code == 1 or strict.code == 3));
  CHECK(strict.err.find("station 8729840") != std::string::npos);
  CHECK(strict.log->requests.empty());
  const auto partial =
      QtCli{never, dir.path()}.options(clock).run(with(args, {"--partial"}));
  INFO(partial.err);
  CHECK((partial.code == 1 or partial.code == 3));
  CHECK(partial.err.find("station 8729841") != std::string::npos);
  CHECK(partial.log->requests.empty());
}

TEST_CASE("--record-cassette: nothing is saved for a usage error",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto recorded = dir.path() / "kept_coops";
  std::filesystem::create_directories(recorded);
  spit(recorded / "exchanges.json", "{}");
  const auto r =
      QtCli{[](const HttpRequest&) { return FakeResponse{}; }, dir.path()}.run(
          {"fetch", "coops", "--station", "1234567", "--product", "air_gap",
           "--start", "2026-10-01T00:00:00Z", "--end", "2026-10-02T00:00:00Z",
           "--catalog", coops_catalog(), "-o", "-", "--format", "csv",
           "--record-cassette", recorded.string()});
  CHECK(r.code == 2);
  CHECK(mov::test::file_text(recorded / "exchanges.json") == "{}");
}

TEST_CASE("--record-cassette: a strict failure saves what came, once",
          "[cli][qt][fetch]") {
  // Station 8729841 fails while 8729840's answer may still be queued: the
  // recording is closed at the end and saved from a copy.
  const mov::test::ScratchDir dir;
  const auto catalog = two_pensacolas(dir.path());
  const auto recorded = dir.path() / "strict_coops";
  std::filesystem::create_directories(recorded);
  spit(recorded / "body7.json", "stale");
  spit(recorded / "body1.json", "an earlier recording's, unhashed name");
  const auto answer = Cassette::load("coops_water_level").script();
  const auto r =
      QtCli{[answer](const HttpRequest& q) {
              if (q.url.toString().contains(QStringLiteral("8729841"))) {
                return FakeResponse{.what = FakeAnswer{.status = 404}};
              }
              return answer(q);
            },
            dir.path()}
          .run({"fetch",
                "coops",
                "--station",
                "8729841,8729840",
                "--product",
                "water_level",
                "--datum",
                "MSL",
                "--start",
                "2026-10-01T00:00:00Z",
                "--end",
                "2026-10-01T01:00:00Z",
                "--catalog",
                catalog.string(),
                "-o",
                "-",
                "--format",
                "csv",
                "--record-cassette",
                recorded.string()});
  CHECK(r.code == 1);
  CHECK(not std::filesystem::exists(recorded / "body7.json"));
  CHECK(not std::filesystem::exists(recorded / "body1.json"));
  CHECK(std::filesystem::exists(recorded / "exchanges.json"));
}

// ---- --units (decision 42) --------------------------------------------------

namespace {

/// The value and unit cells of the CSV row that starts with `prefix`.
std::pair<double, std::string> csv_cells(const std::string& csv,
                                         std::string_view prefix) {
  const auto at = csv.find(prefix);
  REQUIRE(at != std::string::npos);
  const std::string line = csv.substr(at, csv.find('\n', at) - at);
  std::vector<std::string> cells;
  std::size_t from = 0;
  for (std::size_t comma = line.find(','); comma != std::string::npos;
       comma = line.find(',', from)) {
    cells.push_back(line.substr(from, comma - from));
    from = comma + 1;
  }
  cells.push_back(line.substr(from));
  // station_id,station_name,time_utc,quantity,value,status,unit,datum
  constexpr std::size_t value_cell = 4;
  constexpr std::size_t unit_cell = 6;
  REQUIRE(cells.size() > unit_cell);
  return {std::stod(cells[value_cell]), cells[unit_cell]};
}

/// The Pensacola hour as CSV on standard output, with `units` added.
std::string pensacola_csv(const std::filesystem::path& dir,
                          std::initializer_list<std::string> units) {
  const auto cassette = Cassette::load("coops_water_level");
  auto args = with(pensacola_hour, {"--catalog", coops_catalog(), "-o", "-",
                                    "--format", "csv"});
  args.insert(args.end(), units);
  const auto r = QtCli{cassette.script(), dir}.run(args);
  INFO(r.err);
  REQUIRE(r.code == 0);
  return r.out;
}

constexpr std::string_view pensacola_0054 =
    "8729840,Pensacola,2026-10-01T00:54:00.000Z,water_level,";

}  // namespace

TEST_CASE("fetch --units: CSV in metres as sent, or in feet",
          "[cli][qt][fetch][units]") {
  const mov::test::ScratchDir dir;
  const auto [as_sent, sent_unit] =
      csv_cells(pensacola_csv(dir.path(), {}), pensacola_0054);
  CHECK(sent_unit == "m");  // CO-OPS is asked for metric (units=metric)
  const auto [metric, metric_unit] = csv_cells(
      pensacola_csv(dir.path(), {"--units", "metric"}), pensacola_0054);
  CHECK(metric_unit == "m");
  CHECK(metric == as_sent);
  const auto [feet, feet_unit] = csv_cells(
      pensacola_csv(dir.path(), {"--units", "english"}), pensacola_0054);
  CHECK(feet_unit == "ft");
  // CSV writes six decimals.
  CHECK(feet == Catch::Approx(as_sent / 0.3048).margin(5e-7));
}

TEST_CASE("fetch --units english: a JSON file names feet",
          "[cli][qt][fetch][units]") {
  const mov::test::ScratchDir dir;
  const auto cassette = Cassette::load("coops_water_level");
  const auto json = QtCli{cassette.script(), dir.path()}.run(
      with(pensacola_hour,
           {"--catalog", coops_catalog(), "-o",
            (dir.path() / "feet.json").string(), "--units", "english"}));
  INFO(json.err);
  CHECK(json.code == 0);
  const std::string text = mov::test::file_text(dir.path() / "feet.json");
  CHECK(text.find("\"unit\":\"ft\"") != std::string::npos);
  CHECK(text.find("\"unit\":\"m\"") == std::string::npos);
}

TEST_CASE("fetch --units english: IMEDS names feet in its header",
          "[cli][qt][fetch][units]") {
  const mov::test::ScratchDir dir;
  const auto cassette = Cassette::load("coops_water_level");
  const auto imeds = QtCli{cassette.script(), dir.path()}.run(
      with(pensacola_hour, {"--catalog", coops_catalog(), "-o", "-", "--format",
                            "imeds", "--units", "english"}));
  INFO(imeds.err);
  CHECK(imeds.code == 0);
  CHECK(imeds.out.find("UTC    MSL    ft\n") != std::string::npos);
}

TEST_CASE("fetch --units english: station netCDF is refused before the network",
          "[cli][qt][fetch][units]") {
  const mov::test::ScratchDir dir;
  const auto nc = dir.path() / "feet.nc";
  const auto refused =
      QtCli{[](const HttpRequest&) { return FakeResponse{}; }, dir.path()}.run(
          with(pensacola_hour, {"--catalog", coops_catalog(), "-o", nc.string(),
                                "--units", "english"}));
  CHECK(refused.code == 2);
  CHECK(refused.err.find("--units") != std::string::npos);
  CHECK(refused.log == nullptr);  // refused before any transport was made
  CHECK(not std::filesystem::exists(nc));
}

TEST_CASE("fetch --units: the dry run is unaffected",
          "[cli][qt][fetch][units]") {
  const mov::test::ScratchDir dir;
  const auto dry = [&](std::initializer_list<std::string> units) {
    auto args =
        with(pensacola_hour, {"--catalog", coops_catalog(), "--dry-run"});
    args.insert(args.end(), units);
    return QtCli{[](const HttpRequest&) { return FakeResponse{}; }, dir.path()}
        .run(args);
  };
  const auto plain = dry({});
  const auto english = dry({"--units", "english"});
  CHECK(english.code == 0);
  CHECK(english.out == plain.out);
  CHECK(english.log->requests.empty());
}

TEST_CASE("fetch usgs --units metric: discharge in m3/s",
          "[cli][qt][fetch][units]") {
  const mov::test::ScratchDir dir;
  const auto cassette = Cassette::load("usgs_continuous");
  const auto r = QtCli{cassette.script(), dir.path()}.run(
      {"fetch", "usgs", "--station", "USGS-01646500", "--parameter", "00060",
       "--start", "2026-10-01T00:00:00Z", "--end", "2026-10-01T02:00:00Z",
       "--catalog", potomac(dir.path()).string(), "-o", "-", "--format", "csv",
       "--units", "metric"});
  INFO(r.err);
  CHECK(r.code == 0);
  CHECK(r.out.find(",discharge,") != std::string::npos);
  CHECK(r.out.find(",m3/s,") != std::string::npos);
  CHECK(r.out.find(",ft3/s,") == std::string::npos);
}

TEST_CASE("fetch usgs --daily --units metric: daily means in m3/s",
          "[cli][qt][fetch][units]") {
  const mov::test::ScratchDir dir;
  const auto cassette = Cassette::load("usgs_daily");
  const auto r =
      QtCli{cassette.script(), dir.path()}.run({"fetch",
                                                "usgs",
                                                "--station",
                                                "USGS-01646500",
                                                "--parameter",
                                                "00060",
                                                "--daily",
                                                "--statistic",
                                                "mean",
                                                "--start",
                                                "2026-09-01",
                                                "--end",
                                                "2026-09-11",
                                                "--catalog",
                                                potomac(dir.path()).string(),
                                                "-o",
                                                "-",
                                                "--format",
                                                "csv",
                                                "--units",
                                                "metric"});
  INFO(r.err);
  CHECK(r.code == 0);
  CHECK(cassette.unmatched().empty());
  CHECK(r.out.find(",m3/s,") != std::string::npos);
  CHECK(r.out.find(",ft3/s,") == std::string::npos);
  // The recording's first day is 1860 ft3/s; CSV writes six decimals.
  CHECK(r.out.find(std::format(",{:.6f},", 1860.0 * 0.028316846592)) !=
        std::string::npos);
}

TEST_CASE("fetch --units: a series that cannot be converted fails the run",
          "[cli][qt][fetch][units]") {
  const mov::test::ScratchDir dir;
  const auto cassette = Cassette::load("usgs_continuous");
  // The site's discharge in a unit text no family knows.
  const auto script = [base = cassette.script()](const HttpRequest& request) {
    FakeResponse response = base(request);
    std::get<FakeAnswer>(response.what).body.replace("ft^3/s", "ft NGVD");
    return response;
  };
  const auto out = dir.path() / "discharge.csv";
  const auto r = QtCli{script, dir.path()}.run(
      {"fetch", "usgs", "--station", "USGS-01646500", "--parameter", "00060",
       "--start", "2026-10-01T00:00:00Z", "--end", "2026-10-01T02:00:00Z",
       "--catalog", potomac(dir.path()).string(), "-o", out.string(), "--units",
       "metric", "--diagnostics", "json"});
  INFO(r.err);
  CHECK(r.code == 1);
  CHECK(r.err.find("\"code\":\"unit_not_converted\"") != std::string::npos);
  CHECK(r.err.find("station USGS-01646500: its discharge cannot be written "
                   "in --units metric") != std::string::npos);
  CHECK(not std::filesystem::exists(out));
}

namespace {

/// The usgs_continuous cassette for USGS-01646500 and a twin,
/// USGS-01646501, whose discharge is in a unit text no family knows. The
/// data requests are the same for both (by the series' id), so each is
/// answered by whichever cassette has not answered it yet.
mov::test::providers::FakeTransport::Script potomac_and_unknown_unit() {
  return [first = Cassette::load("usgs_continuous").script(),
          twin = Cassette::load("usgs_continuous").script()](
             const HttpRequest& request) {
    if (request.url.toString().contains(QStringLiteral("USGS-01646501"))) {
      HttpRequest as_first = request;
      as_first.url = QUrl{request.url.toString().replace(
          QStringLiteral("USGS-01646501"), QStringLiteral("USGS-01646500"))};
      FakeResponse response = twin(as_first);
      std::get<FakeAnswer>(response.what).body.replace("ft^3/s", "ft NGVD");
      return response;
    }
    const FakeResponse response = first(request);
    return std::holds_alternative<mov::fetch::TransportErrc>(response.what)
               ? twin(request)
               : response;
  };
}

}  // namespace

TEST_CASE("fetch --units --partial: a station not converted is left out",
          "[cli][qt][fetch][units]") {
  const mov::test::ScratchDir dir;
  const auto out = dir.path() / "discharge.csv";
  const auto run = [&](std::initializer_list<std::string> stations,
                       std::initializer_list<std::string> tail) {
    std::string list;
    for (const std::string& s : stations) {
      list += (list.empty() ? "" : ",") + s;
    }
    return QtCli{potomac_and_unknown_unit(), dir.path()}.run(with(
        {"fetch", "usgs", "--station", list, "--parameter", "00060", "--start",
         "2026-10-01T00:00:00Z", "--end", "2026-10-01T02:00:00Z", "--catalog",
         potomac(dir.path(), {"USGS-01646501"}).string(), "-o", out.string(),
         "--units", "metric"},
        tail));
  };
  const std::string_view refused =
      "station USGS-01646501: its discharge cannot be written in --units "
      "metric";

  SECTION("without --partial every refusal is an error, nothing written") {
    const auto r = run({"USGS-01646500", "USGS-01646501"}, {});
    INFO(r.err);
    CHECK(r.code == 1);
    CHECK(r.err.find(std::format("error: {}", refused)) != std::string::npos);
    CHECK(not std::filesystem::exists(out));
  }
  SECTION("with --partial it is a warning; the other station is written") {
    const auto r = run({"USGS-01646500", "USGS-01646501"},
                       {"--partial", "--diagnostics", "json"});
    INFO(r.err);
    CHECK(r.code == 4);
    CHECK(r.err.find("\"severity\":\"warning\"") != std::string::npos);
    CHECK(r.err.find("\"code\":\"unit_not_converted\"") != std::string::npos);
    CHECK(r.err.find("\"subject\":\"USGS-01646501\"") != std::string::npos);
    CHECK(r.err.find("\"severity\":\"error\"") == std::string::npos);
    const std::string csv = mov::test::file_text(out);
    CHECK(csv.find("USGS-01646500,") != std::string::npos);
    CHECK(csv.find("USGS-01646501") == std::string::npos);
    CHECK(csv.find(",m3/s,") != std::string::npos);
  }
  SECTION("with --partial and no other station's data the run failed") {
    const auto r = run({"USGS-01646501"}, {"--partial"});
    INFO(r.err);
    CHECK(r.code == 1);
    CHECK(r.err.find(std::format("warning: {}", refused)) != std::string::npos);
    CHECK(not std::filesystem::exists(out));
  }
}

// ---- the writer queue: interrupts, failures, exceptions ---------------------

namespace {

/// A writer that polls the flag (as io's writers do) and then does `then`.
template <class Then>
mov::cli::qt::WriteSeries polling_writer(Then then) {
  return [then](const mov::cli::FileOutput& output,
                const mov::cli::SeriesData& /*data*/,
                std::chrono::sys_seconds /*now*/,
                const core::StopToken& stop) -> mov::cli::Written {
    return then(output, stop.stop_requested());
  };
}

}  // namespace

TEST_CASE("fetch --units: an interrupt during the conversion, nothing written",
          "[cli][qt][fetch][units][interrupt]") {
  const mov::test::ScratchDir dir;
  const auto out = dir.path() / "never.csv";
  const auto cassette = Cassette::load("coops_water_level");
  const auto r = QtCli{cassette.script(), dir.path()}.interrupt_in_writer().run(
      with(pensacola_hour, {"--catalog", coops_catalog(), "-o", out.string(),
                            "--units", "english"}));
  INFO(r.err);
  CHECK(r.code == 130);
  CHECK(not std::filesystem::exists(out));
  CHECK(r.err.find("error") == std::string::npos);
}

TEST_CASE("fetch: an interrupt during the write, before the runner hears it",
          "[cli][qt][fetch][interrupt]") {
  const mov::test::ScratchDir dir;
  const auto out = dir.path() / "never.csv";
  bool polled = false;
  const auto cassette = Cassette::load("coops_water_level");
  const auto r =
      QtCli{cassette.script(), dir.path()}
          .interrupt_in_writer()
          .writer(polling_writer([&polled](const mov::cli::FileOutput&,
                                           bool stopped) -> mov::cli::Written {
            polled = stopped;
            return std::unexpected{io::Error{io::Cancelled{}}};
          }))
          .run(with(pensacola_hour,
                    {"--catalog", coops_catalog(), "-o", out.string()}));
  INFO(r.err);
  CHECK(polled);  // the flag was set when the writer looked
  CHECK(r.code == 130);
  CHECK(r.err.find("error") == std::string::npos);
}

TEST_CASE("fetch: a directory sync that failed after the rename is committed",
          "[cli][qt][fetch][interrupt]") {
  // The flag is set too: the file is in place, so the run is not 130 (which
  // promises an untouched target) but failed, with the error reported.
  const mov::test::ScratchDir dir;
  const auto out = dir.path() / "placed.csv";
  const auto cassette = Cassette::load("coops_water_level");
  const auto r =
      QtCli{cassette.script(), dir.path()}
          .interrupt_in_writer()
          .writer(polling_writer([](const mov::cli::FileOutput& o,
                                    bool /*stopped*/) -> mov::cli::Written {
            return io::FileWritten{
                .not_durable = io::FileError{
                    .op = io::FileOp::fsync_dir,
                    .path = o.path,
                    .ec = std::make_error_code(std::errc::io_error)}};
          }))
          .run(with(pensacola_hour,
                    {"--catalog", coops_catalog(), "-o", out.string()}));
  INFO(r.err);
  CHECK(r.code == 1);
  CHECK(r.err.find("error: ") != std::string::npos);
  CHECK(r.err.find("placed.csv") != std::string::npos);
}

TEST_CASE("fetch: a writer that throws fails the run, nothing escapes",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto out = dir.path() / "never.csv";
  const auto run = [&](auto thrower) {
    const auto cassette = Cassette::load("coops_water_level");
    return QtCli{cassette.script(), dir.path()}
        .writer(std::move(thrower))
        .run(with(pensacola_hour, {"--catalog", coops_catalog(), "-o",
                                   out.string(), "--diagnostics", "json"}));
  };
  SECTION("out of memory") {
    const auto r = run(polling_writer(
        [](const mov::cli::FileOutput&, bool) -> mov::cli::Written {
          throw std::bad_alloc{};
        }));
    INFO(r.err);
    CHECK(r.code == 1);
    CHECK(r.err.find("\"out_of_memory\"") != std::string::npos);
  }
  SECTION("anything else") {
    const auto r = run(polling_writer(
        [](const mov::cli::FileOutput&, bool) -> mov::cli::Written {
          throw std::runtime_error{"boom"};
        }));
    INFO(r.err);
    CHECK(r.code == 1);
    CHECK(r.err.find("\"internal\"") != std::string::npos);
  }
  CHECK(not std::filesystem::exists(out));
}

TEST_CASE("fetch --timeout: a fetch past its deadline fails, exit 1",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto start = std::chrono::steady_clock::now();
  const auto r =
      QtCli{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
            dir.path()}
          .run(with(pensacola_hour,
                    {"--catalog", coops_catalog(), "-o", "-", "--format", "csv",
                     "--timeout", "1", "--diagnostics", "json"}));
  INFO(r.err);
  CHECK(r.code == 1);
  CHECK(r.err.find("\"fetch.deadline_exceeded\"") != std::string::npos);
  CHECK(std::chrono::steady_clock::now() - start >= std::chrono::seconds{1});
  CHECK(r.log->count(mov::test::providers::FakeLog::Kind::aborted) == 1);
}

TEST_CASE("fetch usgs --api-key-file: the key goes to the transport",
          "[cli][qt][fetch]") {
  const mov::test::ScratchDir dir;
  const auto key_file = dir.path() / "key";
  spit(key_file, "file-key-value\n");
  namespace fs = std::filesystem;
  fs::permissions(key_file, fs::perms::owner_read | fs::perms::owner_write,
                  fs::perm_options::replace);
  const std::vector<std::string> args{"fetch",
                                      "usgs",
                                      "--station",
                                      "USGS-01646500",
                                      "--parameter",
                                      "00060",
                                      "--start",
                                      "2026-10-01T00:00:00Z",
                                      "--end",
                                      "2026-10-01T02:00:00Z",
                                      "--catalog",
                                      potomac(dir.path()).string(),
                                      "--api-key-file",
                                      key_file.string(),
                                      "-o",
                                      "-",
                                      "--format",
                                      "csv"};
  SECTION("a file only its owner reads") {
    const auto r =
        QtCli{[](const HttpRequest&) { return FakeResponse{}; }, dir.path()}
            .env_key("environment-key-value")
            .run(args);
    INFO(r.err);
    REQUIRE(r.log != nullptr);
    REQUIRE(not r.log->requests.empty());
    // --api-key-file wins over MOV_USGS_API_KEY.
    for (const HttpRequest& request : r.log->requests) {
      CHECK((request.api_key.has_value() and
             request.api_key->reveal() == "file-key-value"));
    }
    CHECK(r.err.find("file-key-value") == std::string::npos);
    CHECK(r.out.find("file-key-value") == std::string::npos);
  }
#if !defined(_WIN32)
  SECTION("a file others can read is a usage error, nothing sent") {
    fs::permissions(key_file, fs::perms::others_read, fs::perm_options::add);
    const auto r =
        QtCli{[](const HttpRequest&) { return FakeResponse{}; }, dir.path()}
            .run(args);
    CHECK(r.code == 2);
    CHECK(r.err.find("--api-key-file") != std::string::npos);
    CHECK(r.log == nullptr);
  }
#endif
}

// ---- fetch --progress -------------------------------------------------------

namespace {

/// A script for the one-hour Pensacola water level: a cassette answers each
/// exchange once, so every run replays a fresh one.
mov::test::providers::FakeTransport::Script pensacola_script() {
  return Cassette::load("coops_water_level").script();
}

/// Two stations that both answer like Pensacola (the second asks the second
/// cassette, with its own station number put back), or, with `fail_second`,
/// the second one not found.
mov::test::providers::FakeTransport::Script two_station_script(
    bool fail_second = false) {
  return [first = Cassette::load("coops_water_level").script(),
          second = Cassette::load("coops_water_level").script(),
          fail_second](const HttpRequest& r) {
    const QString url = r.url.toString();
    if (not url.contains(QStringLiteral("8729841"))) {
      return first(r);
    }
    if (fail_second) {
      return FakeResponse{.what = FakeAnswer{.status = 404}};
    }
    HttpRequest renamed = r;
    renamed.url = QUrl{QString{url}.replace(QStringLiteral("8729841"),
                                            QStringLiteral("8729840"))};
    return second(renamed);
  };
}

/// The "fetch: ..." lines of `err`, in order.
std::vector<std::string> progress_lines(std::string_view err) {
  std::vector<std::string> lines;
  for (const auto part : std::views::split(err, '\n')) {
    const std::string_view line{part.begin(), part.end()};
    if (line.starts_with("fetch: ")) {
      lines.emplace_back(line);
    }
  }
  return lines;
}

/// `err` without its progress lines.
std::string without_progress(std::string_view err) {
  std::string rest;
  for (const auto part : std::views::split(err, '\n')) {
    const std::string_view line{part.begin(), part.end()};
    if (not line.empty() and not line.starts_with("fetch: ")) {
      rest.append(line);
      rest.push_back('\n');
    }
  }
  return rest;
}

struct Counts {
  unsigned done;
  unsigned total;
};

/// "fetch: D of T requests" as numbers.
Counts counts_of(std::string_view line) {
  constexpr std::string_view head = "fetch: ";
  constexpr std::string_view mid = " of ";
  constexpr std::string_view tail = " requests";
  REQUIRE(line.starts_with(head));
  REQUIRE(line.ends_with(tail));
  line.remove_prefix(head.size());
  line.remove_suffix(tail.size());
  Counts out{};
  const auto first =
      std::from_chars(line.data(), line.data() + line.size(), out.done);
  REQUIRE(first.ec == std::errc{});
  std::string_view rest{first.ptr, line.data() + line.size()};
  REQUIRE(rest.starts_with(mid));
  rest.remove_prefix(mid.size());
  const auto second =
      std::from_chars(rest.data(), rest.data() + rest.size(), out.total);
  REQUIRE(second.ec == std::errc{});
  REQUIRE(second.ptr == rest.data() + rest.size());
  return out;
}

std::vector<std::string> pensacola_csv(
    std::initializer_list<std::string> tail) {
  return with(with(pensacola_hour, {"--catalog", coops_catalog(), "-o", "-",
                                    "--format", "csv"}),
              tail);
}

/// Both stations of `two_pensacolas`, over `start` to `end`, to standard
/// output.
std::vector<std::string> two_stations_csv(
    const std::filesystem::path& catalog,
    std::initializer_list<std::string> tail,
    std::string start = "2026-10-01T00:00:00Z",
    std::string end = "2026-10-01T01:00:00Z") {
  return with({"fetch", "coops", "--station", "8729840,8729841", "--product",
               "water_level", "--datum", "MSL", "--start", std::move(start),
               "--end", std::move(end), "--catalog", catalog.string(), "-o",
               "-", "--format", "csv"},
              tail);
}

}  // namespace

TEST_CASE("fetch --progress=always: lines on standard error, last is n of n",
          "[cli][qt][fetch][progress]") {
  const mov::test::ScratchDir dir;
  const auto r = QtCli{pensacola_script(), dir.path()}.run(
      pensacola_csv({"--progress=always"}));
  INFO(r.err);
  CHECK(r.code == 0);
  const auto lines = progress_lines(r.err);
  REQUIRE(not lines.empty());
  CHECK(lines.back() == "fetch: 1 of 1 requests");
  CHECK(std::ranges::adjacent_find(lines) == lines.end());  // each a change
  CHECK(r.out.find("8729840,Pensacola") != std::string::npos);
  CHECK(r.out.find("fetch: ") == std::string::npos);
}

TEST_CASE("fetch --progress: the lines sum the stations",
          "[cli][qt][fetch][progress]") {
  const mov::test::ScratchDir dir;
  const auto catalog = two_pensacolas(dir.path());
  const auto r = QtCli{two_station_script(), dir.path()}.run(
      two_stations_csv(catalog, {"--progress=always"}));
  INFO(r.err);
  CHECK(r.code == 0);
  const auto lines = progress_lines(r.err);
  REQUIRE(lines.size() >= 2);
  CHECK(std::ranges::adjacent_find(lines) == lines.end());
  Counts previous{};
  bool total_grew = false;
  for (const auto& line : lines) {
    const Counts now = counts_of(line);
    CHECK(now.done >= previous.done);
    CHECK(now.total >= previous.total);
    CHECK(now.done <= now.total);
    total_grew =
        total_grew or (previous.total != 0 and now.total > previous.total);
    previous = now;
  }
  // Both stations start before either reports: the total goes 1 then 2.
  CHECK(total_grew);
  CHECK(lines.back() == "fetch: 2 of 2 requests");
}

TEST_CASE("fetch --progress --partial: a failed request counts as finished",
          "[cli][qt][fetch][progress]") {
  const mov::test::ScratchDir dir;
  const auto catalog = two_pensacolas(dir.path());
  const auto r = QtCli{two_station_script(true), dir.path()}.run(
      two_stations_csv(catalog, {"--partial", "--progress=always"}));
  INFO(r.err);
  CHECK(r.code == 4);
  const auto lines = progress_lines(r.err);
  REQUIRE(not lines.empty());
  // The 404 is a finished request: the count ends at 2 of 2, and the
  // failure is the exit code and the warning.
  CHECK(lines.back() == "fetch: 2 of 2 requests");
  CHECK(r.err.find("warning: station 8729841") != std::string::npos);
}

TEST_CASE(
    "fetch --progress: standard output and the other diagnostics are "
    "unchanged",
    "[cli][qt][fetch][progress]") {
  const mov::test::ScratchDir dir;
  const auto plain =
      QtCli{pensacola_script(), dir.path()}.run(pensacola_csv({}));
  const auto shown = QtCli{pensacola_script(), dir.path()}.run(
      pensacola_csv({"--progress=always"}));
  CHECK(plain.code == shown.code);
  CHECK(not plain.out.empty());
  CHECK(plain.out == shown.out);
  CHECK(progress_lines(plain.err).empty());
  CHECK(not progress_lines(shown.err).empty());
  CHECK(without_progress(shown.err) == plain.err);
}

TEST_CASE("fetch --progress: when the lines are written",
          "[cli][qt][fetch][progress]") {
  struct Row {
    std::vector<std::string> option;
    bool terminal;
    bool lines;
  };
  const auto row = GENERATE(Row{{}, false, false}, Row{{}, true, false},
                            Row{{"--progress"}, false, false},
                            Row{{"--progress"}, true, true},
                            Row{{"--progress=auto"}, false, false},
                            Row{{"--progress=auto"}, true, true},
                            Row{{"--progress=never"}, true, false},
                            Row{{"--progress=always"}, false, true},
                            Row{{"--progress=always"}, true, true});
  CAPTURE(row.option, row.terminal);
  const mov::test::ScratchDir dir;
  const auto r =
      QtCli{pensacola_script(), dir.path()}
          .terminal(row.terminal)
          .run(row.option.empty() ? pensacola_csv({})
                                  : pensacola_csv({row.option.front()}));
  CHECK(r.code == 0);
  CHECK(progress_lines(r.err).empty() == not row.lines);
}

TEST_CASE(
    "fetch --progress=always: --quiet and --diagnostics json do not "
    "change the lines",
    "[cli][qt][fetch][progress]") {
  const mov::test::ScratchDir dir;
  const auto reference = QtCli{pensacola_script(), dir.path()}.run(
      pensacola_csv({"--progress=always"}));
  const auto quiet = QtCli{pensacola_script(), dir.path()}.run(
      pensacola_csv({"--progress=always", "--quiet"}));
  const auto json = QtCli{pensacola_script(), dir.path()}.run(
      pensacola_csv({"--progress=always", "--diagnostics", "json"}));
  REQUIRE(not progress_lines(reference.err).empty());
  CHECK(progress_lines(quiet.err) == progress_lines(reference.err));
  CHECK(progress_lines(json.err) == progress_lines(reference.err));
  CHECK(quiet.out == reference.out);
}

TEST_CASE("fetch --progress: nothing follows an interrupt",
          "[cli][qt][fetch][progress]") {
  const mov::test::ScratchDir dir;
  const auto catalog = two_pensacolas(dir.path());
  const auto r =
      QtCli{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
            dir.path()}
          .interrupt_on_stderr("fetch: ")
          .settle_exchanges()
          .run(two_stations_csv(catalog, {"--progress=always"}));
  INFO(r.err);
  CHECK(r.code == 130);
  // The interrupt came from inside the first progress line, with the
  // second station's {0, 1} still queued: it must not be written.
  const std::size_t marker = r.err.find(mov::cli::test::interrupt_marker);
  REQUIRE(marker != std::string::npos);
  CHECK(not progress_lines(r.err.substr(0, marker)).empty());
  CHECK(progress_lines(r.err.substr(marker)).empty());
  CHECK(r.live_after_run == 0);
}

TEST_CASE("fetch --progress: stations that make no request print nothing",
          "[cli][qt][fetch][progress]") {
  // A plan past the unit limit: each job ends inside begin(), with a feed
  // that never publishes: no line, and each station reached the fetch.
  const mov::test::ScratchDir dir;
  const auto catalog = two_pensacolas(dir.path());
  const mov::providers::NetworkOptions clock{.clock_start =
                                                 utc("2026-10-16T00:00:00Z")};
  const auto r =
      QtCli{[](const HttpRequest&) { return FakeResponse{}; }, dir.path()}
          .options(clock)
          .run(two_stations_csv(
              catalog,
              {"--interval", "1m", "--max-samples", "1000000000", "--partial",
               "--progress=always", "--diagnostics", "json"},
              "1900-01-01T00:00:00Z", "2026-01-01T00:00:00Z"));
  INFO(r.err);
  CHECK(r.code == 1);  // --partial, and nothing succeeded
  CHECK(r.err.find("\"subject\":\"8729840\"") != std::string::npos);
  CHECK(r.err.find("\"subject\":\"8729841\"") != std::string::npos);
  CHECK(progress_lines(r.err).empty());
  CHECK(r.log->requests.empty());
}

namespace {

/// Kartverket's service: four gauges with Oslo's levels, and eight hours.
FakeResponse kartverket(const HttpRequest& r) {
  const QUrlQuery query{r.url};
  const QString what = query.queryItemValue(QStringLiteral("tide_request"));
  const std::string name = what == "stationlist"     ? "stations.xml"
                           : what == "stationlevels" ? "levels_OSL.xml"
                                                     : "both.xml";
  QByteArray body = fixture_bytes("io/kartverket/" + name);
  if (what == "stationlevels") {
    const QString gauge = query.queryItemValue(QStringLiteral("stationcode"));
    body.replace("code=\"OSL\"", "code=\"" + gauge.toUtf8() + '"');
  }
  return FakeResponse{
      .what = FakeAnswer{.body = std::move(body),
                         .content_type = "text/xml; charset=utf-8"}};
}

}  // namespace

TEST_CASE("a plain gauge network from its catalog to a file",
          "[cli][qt][gauge]") {
  const mov::test::ScratchDir dir;
  const std::string catalog = (dir.path() / "kartverket.json").string();
  const auto run = [&](const std::vector<std::string>& args) {
    return QtCli{kartverket, dir.path()}.run(args);
  };
  const auto built =
      run({"stations", "build", "--provider", "kartverket", "-o", catalog});
  INFO(built.err);
  REQUIRE(built.code == 0);
  CHECK(built.log->requests.size() == 5);

  const auto shown = run({"stations", "show", "--provider", "kartverket",
                          "--station", "osl", "--catalog", catalog});
  CHECK(shown.code == 0);
  CHECK(shown.out.contains("Oslo"));
  CHECK(shown.out.contains("obs"));
  CHECK(shown.out.contains("NN2000"));

  const std::vector<std::string> hours{"fetch",     "kartverket",
                                       "--station", "OSL",
                                       "--start",   "2027-01-02T01:00:00Z",
                                       "--end",     "2027-01-02T09:10:00Z",
                                       "--catalog", catalog};
  const auto both = run(with(hours, {"--series", "obs,pre", "--datum", "NN2000",
                                     "-o", "-", "--format", "csv"}));
  INFO(both.err);
  CHECK(both.code == 0);
  CHECK(both.log->requests.size() == 1);
  // 75.2 cm above chart datum, which is 74.7 cm below NN2000.
  CHECK(both.out.contains("2027-01-02T01:00:00.000Z,water_level,0.005"));
  CHECK(both.out.contains(
      "2027-01-02T01:00:00.000Z,water_level_prediction,0.196"));

  const auto dry = run(with(hours, {"--dry-run"}));
  CHECK(dry.code == 0);
  CHECK(dry.out.contains("https://vannstand.kartverket.no/tideapi.php?"));

  const auto wrong_series =
      run(with(hours, {"--series", "flow", "-o", "-", "--format", "csv"}));
  CHECK(wrong_series.code == 2);
  const auto wrong_datum =
      run(with(hours, {"--datum", "NAVD88", "-o", "-", "--format", "csv"}));
  CHECK(wrong_datum.code == 2);
  CHECK((not wrong_datum.log or wrong_datum.log->requests.empty()));
}

TEST_CASE("stations networks: each network's word and token",
          "[cli][qt][stations]") {
  const mov::test::ScratchDir dir;
  const auto r = QtCli{kartverket, dir.path()}.run({"stations", "networks"});
  CHECK(r.code == 0);
  CHECK(r.out ==
        "coops noaa_coops\nusgs usgs\nndbc ndbc\nkartverket kartverket\n");
}
