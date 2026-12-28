// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The Mapbox access token (docs/gui-design.md §4.12, §5.1): a secret the
// SecretStore keeps, as it keeps providers::ApiKey.

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <utility>

namespace mov::app {

enum class MapboxTokenError : std::uint8_t {
  empty,          ///< nothing but white space
  too_long,       ///< more than MapboxToken::max_bytes after trimming
  bad_character,  ///< a character outside [A-Za-z0-9._-]
  secret,         ///< a secret token ("sk."), which no client may send
};

/// A Mapbox public access token: trimmed, 1 to max_bytes of
/// [A-Za-z0-9._-] (Mapbox's tokens are "pk." and a base64url JWT, about 90
/// bytes), not a secret "sk." token. Only those characters, so the token
/// check and the map send the same bytes: neither escapes nor splits them.
/// No stream operator, no formatter: it cannot reach a log by accident.
class MapboxToken {
 public:
  static constexpr std::size_t max_bytes = 1024;

  [[nodiscard]] static std::expected<MapboxToken, MapboxTokenError> make(
      std::string_view text);

  /// The token itself, for the style's requests and the keychain.
  [[nodiscard]] std::string_view reveal() const& noexcept { return token_; }
  [[nodiscard]] std::string_view reveal() const&& = delete;

  friend bool operator==(const MapboxToken&, const MapboxToken&) = default;

 private:
  explicit MapboxToken(std::string token) : token_{std::move(token)} {}

  std::string token_;
};

}  // namespace mov::app
