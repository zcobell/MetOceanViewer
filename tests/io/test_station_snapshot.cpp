// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// io::parse_station_snapshot (decision 44): a gzipped catalog file, inflated
// under io::max_snapshot_bytes and read without the clock check.

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <string>
#include <variant>

#include "gzip_test_support.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/scratch_dir.hpp"

namespace {

namespace io = mov::io;
using mov::test::bytes_of;
using mov::test::gzip_of;

[[nodiscard]] std::string catalog_text(const std::string& name) {
  return mov::test::read_bytes(
      mov::test::fixture("io/station_catalog/" + name));
}

[[nodiscard]] io::ParseErrc parse_code(const io::Error& error) {
  const auto* parse = std::get_if<io::ParseError>(&error);
  REQUIRE(parse != nullptr);
  return parse->code();
}

}  // namespace

TEST_CASE("a snapshot is a gzipped catalog file", "[io][catalog][snapshot]") {
  const std::string gz = gzip_of(catalog_text("ndbc.json"));
  const auto read = io::parse_station_snapshot(bytes_of(gz), {});
  REQUIRE(read);
  const auto* ndbc = std::get_if<io::NdbcCatalog>(&read->value);
  REQUIRE(ndbc != nullptr);
  CHECK(not ndbc->empty());
}

TEST_CASE("a snapshot dated after the reader's clock still reads",
          "[io][catalog][snapshot]") {
  // future_dated.json is generated 2030-01-01: parse_station_catalog with
  // today's clock refuses it, the snapshot reader does not.
  const std::string gz = gzip_of(catalog_text("future_dated.json"));
  CHECK(io::parse_station_snapshot(bytes_of(gz), {}).has_value());
}

TEST_CASE("a snapshot generated before 1970 reads (no clock arithmetic)",
          "[io][catalog][snapshot]") {
  // Review (P10): a `now` of Time::max() made generated - now overflow for
  // any generated before the epoch; the snapshot reader has no clock.
  std::string text = catalog_text("ndbc.json");
  const std::string from = R"("generated":"2026-10-15T12:00:00Z")";
  const auto at = text.find(from);
  REQUIRE(at != std::string::npos);
  text.replace(at, from.size(), R"("generated":"1969-12-31T23:59:59Z")");
  const std::string gz = gzip_of(text);
  const auto read = io::parse_station_snapshot(bytes_of(gz), {});
  REQUIRE(read);
  CHECK(std::holds_alternative<io::NdbcCatalog>(read->value));
}

TEST_CASE("a snapshot under the caller's text limit",
          "[io][catalog][snapshot]") {
  const std::string gz = gzip_of(catalog_text("ndbc.json"));
  const io::ReadContext ctx{.limits = {.max_text_bytes = 64}};
  const auto read = io::parse_station_snapshot(bytes_of(gz), ctx);
  REQUIRE(not read);
  CHECK(parse_code(read.error()) == io::ParseErrc::too_large);
}

TEST_CASE("a snapshot that is not gzip is bad_gzip",
          "[io][catalog][snapshot]") {
  const std::string plain = catalog_text("ndbc.json");
  const auto read = io::parse_station_snapshot(bytes_of(plain), {});
  REQUIRE(not read);
  CHECK(parse_code(read.error()) == io::ParseErrc::bad_gzip);
}

TEST_CASE("a snapshot that inflates past the budget is too_large",
          "[io][catalog][snapshot]") {
  const std::string padded = std::string(io::max_snapshot_bytes, ' ') + "{}";
  const std::string gz = gzip_of(padded);
  const auto read = io::parse_station_snapshot(bytes_of(gz), {});
  REQUIRE(not read);
  CHECK(parse_code(read.error()) == io::ParseErrc::too_large);
}

TEST_CASE("a snapshot of an invalid catalog fails as the catalog does",
          "[io][catalog][snapshot]") {
  const std::string gz = gzip_of(catalog_text("bad_version.json"));
  const auto read = io::parse_station_snapshot(bytes_of(gz), {});
  REQUIRE(not read);
  CHECK(std::holds_alternative<io::FormatError>(read.error()));
}
