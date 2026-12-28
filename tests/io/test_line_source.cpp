// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// detail::LineSource: lines of an input that is never in memory whole.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "gzip_test_support.hpp"
#include "mov/core/cancelled.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/io/detail/line_source.hpp"
#include "mov/io/error.hpp"

namespace {

using mov::core::StopToken;
using mov::io::Error;
using mov::io::ParseErrc;
using mov::io::ParseError;
using mov::io::detail::ByteSource;
using mov::io::detail::LineSource;
using mov::io::detail::source_of;
using mov::test::bytes_of;
using mov::test::gzip_of;

constexpr std::uint64_t no_limit = std::numeric_limits<std::uint64_t>::max();
constexpr std::size_t long_enough = 1'000'000;

// Every line, or the error after them.
std::expected<std::vector<std::string>, Error> lines_of(
    LineSource source, std::size_t max_bytes = long_enough) {
  std::vector<std::string> lines;
  while (true) {
    const auto line = source.next(max_bytes);
    if (not line) {
      return std::unexpected{line.error()};
    }
    if (not *line) {
      CHECK(source.number() == lines.size());
      return lines;
    }
    lines.emplace_back(**line);
    CHECK(source.number() == lines.size());
  }
}

ParseError parse_error_of(
    const std::expected<std::vector<std::string>, Error>& got) {
  REQUIRE(not got.has_value());
  const auto* error = std::get_if<ParseError>(&got.error());
  REQUIRE(error != nullptr);
  return *error;
}

// The same bytes, at most `piece` of them a read.
ByteSource trickle(std::string_view text, std::size_t piece) {
  return [inner = source_of(bytes_of(text)),
          piece](std::span<std::byte> out) mutable {
    return inner(out.first(std::min(piece, out.size())));
  };
}

}  // namespace

TEST_CASE("lines are the same packed and not", "[io][line_source]") {
  const std::string text =
      "one\n\nthree\r\n" + std::string(200'000, 'x') + "\nlast";
  const std::vector<std::string> expected{"one", "", "three\r",
                                          std::string(200'000, 'x'), "last"};
  const std::string packed = gzip_of(text);
  const std::size_t piece = GENERATE(as<std::size_t>{}, 1, 1000, 1'000'000);
  CAPTURE(piece);
  CHECK(lines_of({trickle(text, piece), no_limit, {}}) == expected);
  CHECK(lines_of({trickle(packed, piece), no_limit, {}}) == expected);
}

TEST_CASE("a last line needs no line end, and one adds no line",
          "[io][line_source]") {
  CHECK(lines_of({source_of(bytes_of("a\nb")), no_limit, {}}) ==
        std::vector<std::string>{"a", "b"});
  CHECK(lines_of({source_of(bytes_of("a\nb\n")), no_limit, {}}) ==
        std::vector<std::string>{"a", "b"});
  CHECK(lines_of({source_of({}), no_limit, {}}) == std::vector<std::string>{});
  CHECK(lines_of({source_of(bytes_of(gzip_of(""))), no_limit, {}}) ==
        std::vector<std::string>{});
}

TEST_CASE("the end stays the end", "[io][line_source]") {
  const std::string text = GENERATE(std::string{"a"}, gzip_of("a"));
  LineSource source{source_of(bytes_of(text)), no_limit, {}};
  REQUIRE(source.next(long_enough).has_value());
  for (int i = 0; i < 2; ++i) {
    const auto line = source.next(long_enough);
    REQUIRE(line.has_value());
    CHECK(not line->has_value());
  }
}

TEST_CASE("a line has a limit, its line end included", "[io][line_source]") {
  const std::string text = "first\n12345\n";
  CHECK(lines_of({source_of(bytes_of(text)), no_limit, {}}, 6).has_value());
  const auto error =
      parse_error_of(lines_of({source_of(bytes_of(text)), no_limit, {}}, 5));
  CHECK(error.code() == ParseErrc::too_large);
  CHECK(error.line() == 1);
}

TEST_CASE("a line past its limit is not read to its end", "[io][line_source]") {
  // 100 MB of one line in 100 kB.
  const std::string bomb = gzip_of(std::string(100'000'000, '1'));
  std::size_t read = 0;
  LineSource source{[inner = source_of(bytes_of(bomb)),
                     &read](std::span<std::byte> out) mutable {
                      auto got = inner(out.first(100));
                      read += got.value_or(0);
                      return got;
                    },
                    no_limit,
                    {}};
  const auto line = source.next(1000);
  REQUIRE(not line.has_value());
  CHECK(std::get<ParseError>(line.error()).code() == ParseErrc::too_large);
  CHECK(read < bomb.size() / 100);
}

TEST_CASE("all of the text has a limit", "[io][line_source]") {
  const std::string text = gzip_of("one\ntwo\nthree\n");
  CHECK(lines_of({source_of(bytes_of(text)), 14, {}}).has_value());
  const auto error =
      parse_error_of(lines_of({source_of(bytes_of(text)), 13, {}}));
  CHECK(error.code() == ParseErrc::too_large);
}

TEST_CASE("gzip that is not whole is not text", "[io][line_source]") {
  const std::string packed = gzip_of("one\ntwo\n");
  const auto error_of = [](const std::string& bytes) {
    return parse_error_of(lines_of({source_of(bytes_of(bytes)), no_limit, {}}));
  };
  // All of the text is there, and only then the trailer is missed.
  CHECK(error_of(packed.substr(0, packed.size() - 1)) ==
        ParseError::make(ParseErrc::bad_gzip,
                         {.line = 1, .column = packed.size() - 1},
                         "truncated gzip stream"));
  CHECK(error_of(packed + packed) ==
        ParseError::make(ParseErrc::bad_gzip,
                         {.line = 1, .column = packed.size()},
                         "a second gzip member"));
  CHECK(error_of(packed + "x").code() == ParseErrc::bad_gzip);
  CHECK(error_of("\x1f\x8bnot a header").code() == ParseErrc::bad_gzip);
}

TEST_CASE("one byte of gzip's magic is text", "[io][line_source]") {
  CHECK(lines_of({source_of(bytes_of("\x1f")), no_limit, {}}) ==
        std::vector<std::string>{"\x1f"});
}

TEST_CASE("the source's errors and a stop come through", "[io][line_source]") {
  const Error disk =
      mov::io::FileError{.op = mov::io::FileOp::read,
                         .path = "x",
                         .ec = std::make_error_code(std::errc::io_error)};
  LineSource failing{
      [&disk](std::span<std::byte>) -> std::expected<std::size_t, Error> {
        return std::unexpected{disk};
      },
      no_limit,
      {}};
  CHECK(failing.next(10).error_or(Error{mov::core::Cancelled{}}) == disk);

  // The magic in two reads, the second of which fails.
  LineSource half{[&disk, calls = 0](std::span<std::byte> out) mutable
                      -> std::expected<std::size_t, Error> {
                    if (++calls == 2) {
                      return std::unexpected{disk};
                    }
                    out.front() = std::byte{0x1F};
                    return std::size_t{1};
                  },
                  no_limit,
                  {}};
  CHECK(half.next(10).error_or(Error{mov::core::Cancelled{}}) == disk);

  LineSource stopped{source_of(bytes_of("a\n")), no_limit,
                     StopToken{[] { return true; }}};
  const auto line = stopped.next(10);
  REQUIRE(not line.has_value());
  CHECK(std::holds_alternative<mov::core::Cancelled>(line.error()));
}
