// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/api_key.hpp"

#include <algorithm>
#include <expected>
#include <string>
#include <string_view>

#include "mov/core/ascii.hpp"

namespace mov::providers {

std::expected<ApiKey, ApiKeyError> ApiKey::make(std::string_view text) {
  const std::string_view key = core::ascii::trim(text);
  if (key.empty()) {
    return std::unexpected{ApiKeyError::empty};
  }
  if (key.size() > max_bytes) {
    return std::unexpected{ApiKeyError::too_long};
  }
  constexpr char first_printable = '!';
  constexpr char last_printable = '~';
  if (not std::ranges::all_of(key, [](char c) {
        return c >= first_printable and c <= last_printable;
      })) {
    return std::unexpected{ApiKeyError::not_printable};
  }
  return ApiKey{std::string{key}};
}

}  // namespace mov::providers
