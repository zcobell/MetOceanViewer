// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// GzipSink and GunzipPieces: gzip where neither side is in memory whole
// (docs/session-format.md).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gzip_test_support.hpp"
#include "mov/io/gzip.hpp"

namespace {

using mov::io::GunzipPieces;
using mov::io::GzipErrc;
using mov::io::GzipError;
using mov::io::GzipSink;
using mov::test::bytes_of;
using mov::test::gzip_of;

// `size` bytes that deflate badly, the same on every run.
std::string noise(std::size_t size) {
  std::mt19937 bits{7};  // NOLINT(cert-msc51-cpp): the same on every run
  std::string out(size, '\0');
  std::ranges::generate(out,
                        [&bits] { return static_cast<char>(bits() & 0xFFU); });
  return out;
}

struct Inflated {
  std::string text;
  bool ended;
  std::uint64_t offset;
};

// All of `gz`, handed over `in` bytes at a time with room for `out`.
std::expected<Inflated, GzipError> inflated(std::string_view gz, std::size_t in,
                                            std::size_t out) {
  GunzipPieces pieces;
  std::string text;
  std::string room(out, '\0');
  auto rest = bytes_of(gz);
  while (true) {
    const auto step = pieces.step(rest.first(std::min(in, rest.size())), room);
    if (not step) {
      return std::unexpected{step.error()};
    }
    text.append(room, 0, step->made);
    rest = rest.subspan(step->taken);
    if (step->taken == 0 and step->made == 0) {
      return Inflated{.text = std::move(text),
                      .ended = pieces.ended(),
                      .offset = pieces.offset()};
    }
  }
}

}  // namespace

TEST_CASE("a member inflates whatever the pieces are", "[io][gzip]") {
  const auto [in, out] =
      GENERATE(std::pair<std::size_t, std::size_t>{1, 1},
               std::pair<std::size_t, std::size_t>{3, 5000},
               std::pair<std::size_t, std::size_t>{5000, 7},
               std::pair<std::size_t, std::size_t>{std::size_t{1} << 22,
                                                   std::size_t{1} << 22});
  const std::string plain = std::string(20'000, 'a') + noise(3000);
  const std::string gz = gzip_of(plain);
  const auto got = inflated(gz, in, out);
  REQUIRE(got.has_value());
  CHECK(got->text == plain);
  CHECK(got->ended);
  CHECK(got->offset == gz.size());
}

TEST_CASE("an input that ends early is seen by its reader", "[io][gzip]") {
  const std::string gz = gzip_of(noise(2000));
  // The last byte is the length's: all of the text was there.
  for (const std::size_t kept :
       {std::size_t{0}, std::size_t{1}, std::size_t{11}, gz.size() / 2,
        gz.size() - 1}) {
    CAPTURE(kept);
    const auto got = inflated(std::string_view{gz}.substr(0, kept), 100, 100);
    REQUIRE(got.has_value());
    CHECK(not got->ended);
    CHECK(got->offset == kept);
  }
}

TEST_CASE("the errors in pieces are gunzip's", "[io][gzip]") {
  const std::string gz = gzip_of("some text");
  SECTION("a second member") {
    const auto got = inflated(gz + gz, 4, 100);
    CHECK(got.error_or(GzipError{}) ==
          GzipError{.code = GzipErrc::extra_member, .offset = gz.size()});
  }
  SECTION("a second member of which one byte has come") {
    const auto got = inflated(gz + gz, 1, 100);
    CHECK(got.error_or(GzipError{}) ==
          GzipError{.code = GzipErrc::extra_member, .offset = gz.size()});
  }
  SECTION("other bytes after it") {
    const auto got = inflated(gz + "\n", 1000, 100);
    CHECK(got.error_or(GzipError{}) ==
          GzipError{.code = GzipErrc::trailing_bytes, .offset = gz.size()});
  }
  SECTION("a wrong CRC") {
    std::string bad = gz;
    bad[bad.size() - 6] = static_cast<char>(bad[bad.size() - 6] ^ 1);
    const auto got = inflated(bad, 1000, 100);
    REQUIRE(not got.has_value());
    CHECK(got.error().code == GzipErrc::corrupt);
  }
  SECTION("no gzip at all") {
    const auto got = inflated("{\"format\":1}", 1000, 100);
    REQUIRE(not got.has_value());
    CHECK(got.error().code == GzipErrc::corrupt);
  }
}

TEST_CASE("what inflates before the damage is given first", "[io][gzip]") {
  const std::string plain = noise(5000);
  std::string bad = gzip_of(plain);
  bad[bad.size() - 6] = static_cast<char>(bad[bad.size() - 6] ^ 1);  // its CRC
  GunzipPieces pieces;
  std::string room(plain.size() + 1, ' ');
  const auto step = pieces.step(bytes_of(bad), room);
  REQUIRE(step.has_value());
  CHECK(room.substr(0, step->made) == plain);
  CHECK_FALSE(pieces.ended());
  // The error comes next, whatever is asked for, and stays.
  for (const std::string_view more :
       {std::string_view{}, std::string_view{bad}}) {
    const auto after = pieces.step(bytes_of(more), room);
    REQUIRE_FALSE(after.has_value());
    CHECK(after.error().code == GzipErrc::corrupt);
  }
}

TEST_CASE("GzipSink writes a member that gunzip reads", "[io][gzip]") {
  const std::string plain = std::string(300'000, 'b') + noise(3'000'000);
  std::string gz;
  std::size_t pieces = 0;
  GzipSink sink{[&](std::string_view piece) {
    gz += piece;
    ++pieces;
    return true;
  }};
  REQUIRE(sink.write(""));
  REQUIRE(sink.write(std::string_view{plain}.substr(0, 10)));
  REQUIRE(sink.write(std::string_view{plain}.substr(10)));
  REQUIRE(sink.finish());
  CHECK(mov::io::gunzip(bytes_of(gz), plain.size()) == plain);
  // Handed over as it is made, not at the end.
  CHECK(pieces > 40);
  // RFC 1952: no name, no comment (FLG) and no time (MTIME).
  CHECK(gz.substr(3, 5) == std::string(5, '\0'));
}

TEST_CASE("GzipSink of nothing is a member of nothing", "[io][gzip]") {
  std::string gz;
  GzipSink sink{[&gz](std::string_view piece) {
    gz += piece;
    return true;
  }};
  REQUIRE(sink.finish());
  CHECK(mov::io::gunzip(bytes_of(gz), 0) == std::string{});
}

TEST_CASE("GzipSink stops when it is told to", "[io][gzip]") {
  std::size_t calls = 0;
  GzipSink sink{[&calls](std::string_view) {
    ++calls;
    return false;
  }};
  CHECK(not sink.write(noise(1'000'000)));
  CHECK(not sink.write("more"));
  CHECK(not sink.finish());
  CHECK(calls == 1);
}
