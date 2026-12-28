// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/layer_color.hpp"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace mov::view {

namespace {

/// The two hexadecimal digits at `at`. Precondition: they are in `text`.
[[nodiscard]] std::optional<std::uint8_t> channel(std::string_view text,
                                                  std::size_t at) {
  const std::string_view digits = text.substr(at, 2);
  const char* const begin = std::to_address(digits.begin());
  const char* const end = std::to_address(digits.end());
  std::uint8_t value{};
  const auto [stop, error] = std::from_chars(begin, end, value, 16);
  return error == std::errc{} and stop == end ? std::optional{value}
                                              : std::nullopt;
}

}  // namespace

std::optional<OwnColor> parse_own_color(std::string_view text) {
  if (text.size() != 7 or not text.starts_with('#')) {
    return std::nullopt;
  }
  const auto red = channel(text, 1);
  const auto green = channel(text, 3);
  const auto blue = channel(text, 5);
  if (not red or not green or not blue) {
    return std::nullopt;
  }
  return OwnColor{.red = *red, .green = *green, .blue = *blue};
}

std::string to_string(OwnColor color) {
  return std::format("#{:02x}{:02x}{:02x}", color.red, color.green, color.blue);
}

}  // namespace mov::view
