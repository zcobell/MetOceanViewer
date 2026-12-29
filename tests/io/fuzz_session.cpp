// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Fuzzes the session reader (docs/session-format.md) with the text of a
// session, and with a gzip stream when the input starts as one. Laws:
//  - no crash, UB or hang, and no more memory than the reader was allowed;
//  - a session the reader returns is one the writer can write, and it survives
//    the round trip: parse(format(s)) == s, with no warning, and the same text
//    again;
//  - a refusal is a ParseError with a line inside the text, or a FormatError;
//    never a FileError, NcError or Cancelled.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string>
#include <variant>

#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

namespace {

[[noreturn]] void fail() { std::abort(); }

// Small, so that an input cannot ask for much: an axis of a few bytes can name
// four million times.
constexpr std::size_t memory = std::size_t{8} << 20;

bool is_packed(std::span<const std::byte> bytes) {
  return bytes.size() >= 2 and bytes[0] == std::byte{0x1f} and
         bytes[1] == std::byte{0x8b};
}

void check_error(const mov::io::Error& error,
                 std::span<const std::byte> bytes) {
  if (const auto* const p = std::get_if<mov::io::ParseError>(&error)) {
    const auto lines =
        static_cast<std::size_t>(std::ranges::count(bytes, std::byte{'\n'})) +
        1;
    if (p->line() < 1 or (not is_packed(bytes) and p->line() > lines)) {
      fail();
    }
    return;
  }
  if (not std::holds_alternative<mov::io::FormatError>(error)) {
    fail();
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const auto bytes = std::as_bytes(std::span{data, size});
  const mov::io::ReadContext ctx{.limits = {.max_result_bytes = memory}};
  const auto read = mov::io::parse_session(bytes, ctx);
  if (not read) {
    check_error(read.error(), bytes);
    return 0;
  }
  const auto once = mov::io::format_session(read->value);
  if (not once) {
    fail();  // what the reader returns, the writer must write
  }
  // Without the lower limit: a run of one time can be written longer than it
  // was read, and the answers' text counts.
  const auto again =
      mov::io::parse_session(std::as_bytes(std::span{*once}), {});
  if (not again or not again->warnings.empty() or again->value != read->value) {
    fail();
  }
  const auto twice = mov::io::format_session(again->value);
  if (not twice or *twice != *once) {
    fail();
  }
  return 0;
}
