// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// libFuzzer target: parse_civil_time must never crash, and
//  - what it accepts is a date that exists at a time within the day;
//  - format_civil_time writes it as text that parses back to the same time;
//  - spaces around the text change nothing.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>

#include "mov/view/civil_time.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

namespace {

void require(bool holds) {
  if (not holds) {
    std::abort();
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  // libFuzzer hands bytes; the parser reads text.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  const std::string_view text{reinterpret_cast<const char*>(data), size};
  const auto parsed = mov::view::parse_civil_time(text);
  require(mov::view::parse_civil_time(" " + std::string{text} + " ") == parsed);
  if (not parsed) {
    return 0;
  }
  require(parsed->date.ok());
  require(parsed->time_of_day >= std::chrono::minutes{0} and
          parsed->time_of_day < std::chrono::days{1});
  require(mov::view::parse_civil_time(mov::view::format_civil_time(*parsed)) ==
          parsed);
  return 0;
}
