// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/mapbox_token.hpp"

#include <algorithm>
#include <expected>
#include <string>
#include <string_view>

#include "mov/core/ascii.hpp"

namespace mov::app {

std::expected<MapboxToken, MapboxTokenError> MapboxToken::make(
    std::string_view text) {
  const std::string_view token = core::ascii::trim(text);
  if (token.empty()) {
    return std::unexpected{MapboxTokenError::empty};
  }
  if (token.size() > max_bytes) {
    return std::unexpected{MapboxTokenError::too_long};
  }
  if (not std::ranges::all_of(token, [](char c) {
        return core::ascii::is_alnum(c) or c == '.' or c == '_' or c == '-';
      })) {
    return std::unexpected{MapboxTokenError::bad_character};
  }
  if (token.starts_with("sk.")) {
    return std::unexpected{MapboxTokenError::secret};
  }
  return MapboxToken{std::string{token}};
}

}  // namespace mov::app
