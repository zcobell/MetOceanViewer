// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// check_station_snapshots DIR: the package gate over the station snapshots
// (decision 44; docs/providers-design.md section 7.1). Each of
// DIR/{noaa_coops,usgs,ndbc}.json.gz must read with
// io::parse_station_snapshot (one gzip member, inflating to at most
// io::max_snapshot_bytes, a valid catalog), name its own provider and list
// at least one station: an empty catalog is the placeholder a package must
// not ship (Nate N7). Prints one line per problem to standard error; exit 0
// when there is none, 1 otherwise. Registered as the ctest
// station_snapshots_not_empty (MOV_REQUIRE_STATION_SNAPSHOTS) and run over
// tests/cmake/station_snapshots/ by its _rejects_placeholders twin.

#include <cstddef>
#include <cstdio>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/core/station.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"

namespace {

namespace io = mov::io;

// The error as one line for this tool's report; the CLI's describe() lives
// in a layer above io.
[[nodiscard]] std::string error_text(const io::Error& error) {
  return std::visit(
      mov::core::Overloaded{
          [](const io::ParseError& e) {
            return std::format("parse error {} at line {}: {}",
                               static_cast<int>(e.code()), e.line(),
                               e.context());
          },
          [](const io::FormatError& e) {
            return std::format("format error {}: {}", static_cast<int>(e.code),
                               e.subject);
          },
          [](const io::FileError& e) {
            return std::format("file error: {}", e.ec.message());
          },
          [](const io::NcError&) { return std::string{"netCDF error"}; },
          [](const io::Cancelled&) { return std::string{"cancelled"}; }},
      error);
}

// The problem with one snapshot, if any.
[[nodiscard]] std::optional<std::string> check(const std::filesystem::path& dir,
                                               std::string_view provider) {
  const std::filesystem::path path = dir / (std::string{provider} + ".json.gz");
  std::ifstream in{path, std::ios::binary};
  if (not in) {
    return std::format("{}.json.gz is missing", provider);
  }
  const std::vector<char> bytes{std::istreambuf_iterator<char>{in},
                                std::istreambuf_iterator<char>{}};
  if (in.bad()) {
    return std::format("{}.json.gz could not be read", provider);
  }
  const auto read =
      io::parse_station_snapshot(std::as_bytes(std::span{bytes}), {});
  if (not read) {
    return std::format("{}.json.gz: {}", provider, error_text(read.error()));
  }
  if (mov::core::to_token(io::source_of(read->value)) != provider) {
    return std::format("{}.json.gz holds another provider's catalog", provider);
  }
  const bool empty =
      std::visit([](const auto& c) { return c.empty(); }, read->value);
  if (empty) {
    return std::format("{}.json.gz lists no station (the placeholder)",
                       provider);
  }
  return std::nullopt;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    const std::span args{argv, static_cast<std::size_t>(argc)};
    if (args.size() != 2) {
      std::println(stderr, "usage: check_station_snapshots DIR");
      return 2;
    }
    const std::filesystem::path dir{args[1]};
    bool ok = true;
    for (const std::string_view provider : {"noaa_coops", "usgs", "ndbc"}) {
      if (const auto problem = check(dir, provider)) {
        std::println(stderr, "{}", *problem);
        ok = false;
      }
    }
    if (not ok) {
      std::println(stderr,
                   "Station snapshots not fit to ship "
                   "(tools/update_station_snapshot.sh)");
      return 1;
    }
    std::println("Every station snapshot in {} lists stations", dir.string());
    return 0;
  } catch (const std::exception& e) {
    // C stdio, which does not throw, so nothing escapes main.
    std::fputs("check_station_snapshots: ", stderr);
    std::fputs(e.what(), stderr);
    std::fputs("\n", stderr);
    return 1;
  } catch (...) {
    std::fputs("check_station_snapshots: unknown exception\n", stderr);
    return 1;
  }
}
