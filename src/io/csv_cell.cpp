// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/csv_cell.hpp"

#include <format>
#include <iterator>
#include <string>
#include <string_view>

#include "mov/core/time.hpp"
#include "mov/io/detail/civil_time.hpp"

namespace mov::io {

namespace {

// The characters a spreadsheet takes as the start of a formula (OWASP).
constexpr bool starts_formula(char c) {
  return c == '=' or c == '+' or c == '-' or c == '@' or c == '\t' or c == '\r';
}

}  // namespace

void append_csv_text(std::string& out, std::string_view text) {
  const bool guard = not text.empty() and starts_formula(text.front());
  const bool quote = text.find_first_of(",;\"\r\n") != std::string_view::npos;
  if (quote) {
    out += '"';
  }
  if (guard) {
    out += '\'';
  }
  for (const char c : text) {
    if (c == '"' and quote) {
      out += '"';
    }
    out += c;
  }
  if (quote) {
    out += '"';
  }
}

std::string csv_text(std::string_view text) {
  std::string out;
  append_csv_text(out, text);
  return out;
}

void append_csv_time(std::string& out, core::Time time) {
  const detail::CivilTime c = detail::civil_fields(time);
  std::format_to(std::back_inserter(out),
                 "{}{:04}-{:02}-{:02}T{:02}:{:02}:{:02}.{:03}Z",
                 c.year < 0 ? "-" : "", c.year < 0 ? -c.year : c.year, c.month,
                 c.day, c.hour, c.minute, c.second, c.millisecond);
}

}  // namespace mov::io
