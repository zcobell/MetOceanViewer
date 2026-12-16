// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The peak memory of a large fetch (hidden: run it alone, so ru_maxrss is
// this run's): 20 CO-OPS stations, 273 days of 6-minute water levels each,
// to a CSV file with --units english, over a FakeTransport that makes up
// the bodies. MOV_BENCH_CACHE_OFF=1 turns the result cache off, as the
// program does.
//   mov_cli_qt_tests "[.rss]"

#include <sys/resource.h>

#include <QString>
#include <QUrlQuery>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/scratch_dir.hpp"
#include "qt_cli_harness.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
using core::provider::Coops;
using mov::cli::test::FakeAnswer;
using mov::cli::test::FakeResponse;
using mov::cli::test::QtCli;
using mov::providers::HttpRequest;

constexpr int stations = 20;

/// The fixture catalog's Pensacola, and `stations - 1` twins of it.
std::filesystem::path many_pensacolas(const std::filesystem::path& dir) {
  const auto now = core::parse_utc_datetime("2026-10-16T00:00:00Z").value();
  auto read =
      io::read_station_catalog(
          mov::test::fixture("io/station_catalog/coops_lists.json"), now, {})
          .and_then([](io::Read<io::StationCatalog> r) {
            return io::catalog_of<Coops>(std::move(r));
          });
  REQUIRE(read);
  const auto& catalog = read->value;
  const auto first =
      *catalog.find(core::StationId<Coops>::make("8729840").value());
  std::vector<io::CatalogEntry<Coops>> entries{first};
  for (int i = 1; i < stations; ++i) {
    auto twin = first;
    twin.station.id =
        core::StationId<Coops>::make(std::format("{}", 8729840 + (i * 100)))
            .value();
    entries.push_back(twin);
  }
  const auto path = dir / "many.json";
  REQUIRE(io::write_station_catalog(
      path, io::StationCatalog{
                io::Catalog<Coops>::make(catalog.header(), entries).value()}));
  return path;
}

/// A CO-OPS water-level body: a sample every 6 minutes from begin_date to
/// end_date, both included.
FakeResponse water_levels(const HttpRequest& r) {
  const QUrlQuery query{r.url};
  const auto parse = [&](const char* name) {
    const std::string text =
        query.queryItemValue(QString::fromLatin1(name)).toStdString();
    // yyyyMMdd HH:mm
    return core::parse_utc_datetime(
               std::format("{}-{}-{}T{}:00Z", text.substr(0, 4),
                           text.substr(4, 2), text.substr(6, 2),
                           text.substr(9, 5)))
        .value();
  };
  const core::Time begin = parse("begin_date");
  const core::Time end = parse("end_date");
  std::string body =
      R"({"metadata":{"id":"8729840","name":"Pensacola","lat":"30.4044",)"
      R"("lon":"-87.2112"}, "data": [)";
  int i = 0;
  for (core::Time t = begin; t <= end; t += std::chrono::minutes{6}, ++i) {
    body += std::format(
        R"({}{{"t":"{:%Y-%m-%d %H:%M}", "v":"{:.3f}", "s":"0.004", )"
        R"("f":"0,0,0,0", "q":"v"}})",
        i == 0 ? "" : ",", std::chrono::floor<std::chrono::minutes>(t),
        0.4 + (0.001 * (i % 500)));
  }
  body += "]}";
  return FakeResponse{.what =
                          FakeAnswer{.body = QByteArray::fromStdString(body)}};
}

long peak_rss_kib() {
  rusage usage{};
  getrusage(RUSAGE_SELF, &usage);
  return usage.ru_maxrss;
}

}  // namespace

TEST_CASE("peak memory of a large fetch", "[.rss]") {
  const mov::test::ScratchDir dir;
  const auto out = dir.path() / "many.csv";
  QtCli cli{water_levels, dir.path()};
  const char* off = std::getenv("MOV_BENCH_CACHE_OFF");
  if (off != nullptr and std::string_view{off} == "1") {
    cli.options(
        mov::providers::NetworkOptions{.cache_bytes = 0, .cache_entries = 0});
  }
  const long before = peak_rss_kib();
  const auto r =
      cli.run({"fetch", "coops", "--bbox", "-88,30,-87,31", "--product",
               "water_level", "--datum", "MSL", "--start",
               "2026-01-01T00:00:00Z", "--end", "2026-10-01T00:00:00Z",
               "--catalog", many_pensacolas(dir.path()).string(), "-o",
               out.string(), "--units", "english"});
  INFO(r.err.substr(0, 2000));
  REQUIRE(r.code == 0);
  std::cout << std::format("rss: before {} KiB, peak {} KiB, output {} B\n",
                           before, peak_rss_kib(),
                           std::filesystem::file_size(out));
}
