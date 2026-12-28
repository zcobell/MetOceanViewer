// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The series writers' stop token: checked between the chunks that go to the
// disk, between the data variables of the station netCDF writer, and
// right before every rename. A stop is Cancelled with the target as it was and
// no temporary file left; a stop that comes after the rename changes nothing.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/stop_token.hpp"
#include "mov/io/csv_export.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_written.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/netcdf_library.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/series_json.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/test/scratch_dir.hpp"
#include "station_nc_canonical.hpp"

namespace {

using mov::core::StopToken;
using mov::test::ScratchDir;
using Written = std::expected<void, mov::io::Error>;
using Writer =
    std::function<Written(const std::filesystem::path&,
                          const mov::core::StationTable&, const StopToken&)>;

/// Two stations of 4000 rows against `datum`: every text format is several
/// 64 KiB chunks.
mov::core::StationTable large_table(std::string_view datum = "MSL") {
  std::string text = std::format(
      "% IMEDS generic format\n% year month day hour min sec value\n"
      "MetOceanViewer    UTC    {}    m\n",
      datum);
  for (int s = 0; s < 2; ++s) {
    text += std::format("S{}    30.0    -90.0\n", s);
    for (int r = 0; r < 4000; ++r) {
      text += std::format("2020 01 {:02} {:02} {:02} 00 {:.3f}\n", 1 + r / 1440,
                          (r / 60) % 24, r % 60, r / 1000.0);
    }
  }
  auto read = mov::io::parse_imeds(text, mov::io::ReadContext{});
  REQUIRE(read.has_value());
  return std::move(read->value.table);
}

Written drop_warnings(std::expected<mov::io::FileWritten, mov::io::Error>&& r) {
  return std::move(r).transform([](const auto&) {});
}

struct NamedWriter {
  const char* name;
  Writer write;
};

std::vector<NamedWriter> writers() {
  return {
      {.name = "out.csv",
       .write = [](const auto& p, const auto& t,
                   const auto& s) { return mov::io::write_csv(p, t, s); }},
      {.name = "tables.csv",
       .write =
           [](const auto& p, const auto& t, const auto& s) {
             // Several tables in one file (a compare export): the
             // stations again against another datum.
             const std::vector<mov::core::StationTable> tables{
                 t, large_table("MLLW")};
             return mov::io::write_csv(
                 p, std::span<const mov::core::StationTable>{tables}, s);
           }},
      {.name = "out.imeds",
       .write =
           [](const auto& p, const auto& t, const auto& s) {
             return drop_warnings(
                 mov::io::write_imeds(p, t, "MetOceanViewer", s));
           }},
      {.name = "out.json",
       .write =
           [](const auto& p, const auto& t, const auto& s) {
             return mov::io::write_series_json(p, t, {}, s);
           }},
      {.name = "out.nc",
       .write =
           [](const auto& p, const auto& t, const auto& s) {
             return drop_warnings(mov::io::write_station_netcdf(
                 p, t, {}, mov::test::station_nc::canonical_now(), s));
           }},
  };
}

bool cancelled(const Written& w) {
  return not w and std::holds_alternative<mov::io::Cancelled>(w.error());
}

}  // namespace

TEST_CASE("series writers: a stop leaves the target as it was",
          "[io][writer_stop]") {
  const mov::core::StationTable table = large_table();
  for (const NamedWriter& w : writers()) {
    CAPTURE(w.name);
    const ScratchDir dir;
    const std::filesystem::path target = dir / w.name;
    mov::test::write_bytes(target, "precious");
    // Stopped from the start, and stopped at each check in turn: Cancelled
    // and untouched, or (once every check has passed) written.
    bool saw_written = false;
    for (int checks = 0; checks < 64 and not saw_written; ++checks) {
      CAPTURE(checks);
      int seen = 0;
      const StopToken stop{[&] { return ++seen > checks; }};
      const Written written = w.write(target, table, stop);
      if (written) {
        saw_written = true;
        CHECK(mov::test::read_bytes(target) != "precious");
        // The text writers check before every chunk: several checks.
        CHECK(checks >= 2);
      } else {
        REQUIRE(cancelled(written));
        CHECK(mov::test::read_bytes(target) == "precious");
      }
      CHECK(mov::test::entry_names(dir.path()) ==
            std::vector<std::string>{w.name});
    }
    CHECK(saw_written);
  }
}

TEST_CASE("series writers: the default token never stops",
          "[io][writer_stop]") {
  const mov::core::StationTable table = large_table();
  for (const NamedWriter& w : writers()) {
    CAPTURE(w.name);
    const ScratchDir dir;
    CHECK(w.write(dir / w.name, table, StopToken{}).has_value());
  }
}

TEST_CASE("the daily writers take a stop token too", "[io][writer_stop]") {
  const auto daily = mov::test::station_nc::daily_orthogonal();
  const StopToken stop{[] { return true; }};
  const ScratchDir dir;
  CHECK(cancelled(mov::io::write_csv(dir / "d.csv", daily.stations, stop)));
  CHECK(cancelled(
      mov::io::write_series_json(dir / "d.json", daily.stations, stop)));
  CHECK(cancelled(drop_warnings(mov::io::write_station_netcdf(
      dir / "d.nc", daily.stations, daily.options,
      mov::test::station_nc::canonical_now(), stop))));
  CHECK(mov::test::entry_names(dir.path()).empty());
}

TEST_CASE("netCDF-C's text for a status", "[io][writer_stop]") {
  CHECK(mov::io::nc::status_text(0) == "No error");
  CHECK(not mov::io::nc::status_text(-51).empty());
}
