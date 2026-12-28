// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/detail/session_header.hpp"

#include <array>
#include <string>
#include <string_view>

#include "mov/io/detail/json.hpp"
#include "mov/io/read_limits.hpp"

namespace mov::io::detail {

namespace {

constexpr std::string_view session_format{"metoceanviewer-session"};

constexpr std::array header_fields{
    json::Field{.name = "format", .keep = &json::leaf}};
constexpr json::Keep header_schema{.fields = header_fields};

}  // namespace

bool is_session_header(std::string_view line) {
  const auto parsed = json::parse(line, header_schema, ReadContext{});
  if (not parsed) {
    return false;
  }
  const json::Value* const format = json::member(parsed->root, "format");
  const std::string* const name =
      format != nullptr ? json::as_string(*format) : nullptr;
  return name != nullptr and *name == session_format;
}

}  // namespace mov::io::detail
