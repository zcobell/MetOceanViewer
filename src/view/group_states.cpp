// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/group_states.hpp"

#include <algorithm>
#include <string_view>

#include "mov/view/country.hpp"

namespace mov::view {

namespace {

[[nodiscard]] bool is_token(std::string_view token) noexcept {
  const auto lower = [](char c) { return c >= 'a' and c <= 'z'; };
  const auto digit = [](char c) { return c >= '0' and c <= '9'; };
  return not token.empty() and lower(token.front()) and
         std::ranges::all_of(
             token, [&](char c) { return lower(c) or digit(c) or c == '_'; });
}

}  // namespace

bool is_group_key(std::string_view key) noexcept {
  constexpr std::string_view country = "country:";
  constexpr std::string_view network = "network:";
  if (key.starts_with(country)) {
    const std::string_view rest = key.substr(country.size());
    return rest == "international" or CountryCode::make(rest).has_value();
  }
  return key.starts_with(network) and is_token(key.substr(network.size()));
}

}  // namespace mov::view
