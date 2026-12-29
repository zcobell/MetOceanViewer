// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The text of a session for the tests: reading it, changing it, and what a
// refusal says.

#pragma once

#include <algorithm>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <expected>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "gzip_test_support.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "mov/io/warning.hpp"

namespace mov::test::session {

using Result = std::expected<io::Read<io::SessionFile>, io::Error>;

[[nodiscard]] inline Result parse(std::string_view text,
                                  const io::ReadContext& ctx = {}) {
  return io::parse_session(bytes_of(text), ctx);
}
[[nodiscard]] inline std::string written(const io::SessionFile& session) {
  return io::format_session(session).value();
}

[[nodiscard]] inline std::vector<std::string> lines_of(std::string_view text) {
  REQUIRE(text.ends_with('\n'));
  text.remove_suffix(1);
  return core::to_vector(text | std::views::split('\n') |
                         std::views::transform([](auto&& line) {
                           return std::string{std::string_view{line}};
                         }));
}
[[nodiscard]] inline std::string joined(const std::vector<std::string>& lines) {
  return core::joined(lines, "\n") + "\n";
}

// `text` with its one `from` as `to`.
[[nodiscard]] inline std::string with(std::string text, std::string_view from,
                                      std::string_view to) {
  const auto at = text.find(from);
  CAPTURE(from);
  REQUIRE(at != std::string::npos);
  REQUIRE(text.find(from, at + 1) == std::string::npos);
  return text.replace(at, from.size(), to);
}
// The same of the first of them.
[[nodiscard]] inline std::string with_first(std::string text,
                                            std::string_view from,
                                            std::string_view to) {
  const auto at = text.find(from);
  CAPTURE(from);
  REQUIRE(at != std::string::npos);
  return text.replace(at, from.size(), to);
}
[[nodiscard]] inline std::string as_version(std::string text,
                                            std::string_view version) {
  return with(std::move(text), R"("version":"1.0")",
              std::format(R"("version":"{}")", version));
}

struct Damage {
  io::ParseErrc code;
  std::size_t line;
  friend bool operator==(const Damage&, const Damage&) = default;
};
[[nodiscard]] inline std::optional<Damage> damage_of(const Result& read) {
  if (read) {
    return std::nullopt;
  }
  const auto* const parse = std::get_if<io::ParseError>(&read.error());
  return parse == nullptr ? std::nullopt
                          : std::optional{Damage{.code = parse->code(),
                                                 .line = parse->line()}};
}
[[nodiscard]] inline std::optional<io::FormatErrc> refusal_of(
    const Result& read) {
  if (read) {
    return std::nullopt;
  }
  const auto* const format = std::get_if<io::FormatError>(&read.error());
  return format == nullptr ? std::nullopt : std::optional{format->code};
}

[[nodiscard]] inline bool has(const std::vector<io::Warning>& warnings,
                              io::WarningCode code, std::string_view subject) {
  return std::ranges::any_of(warnings, [&](const io::Warning& w) {
    return w.code == code and w.subject == subject;
  });
}

}  // namespace mov::test::session
