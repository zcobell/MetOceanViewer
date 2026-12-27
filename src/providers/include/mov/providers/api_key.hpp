// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

namespace mov::providers {

enum class ApiKeyError : std::uint8_t {
  empty,          ///< nothing but white space
  too_long,       ///< more than ApiKey::max_bytes after trimming
  not_printable,  ///< a byte outside printable ASCII (0x21-0x7E)
};

/// The USGS API key (docs/providers-design.md §8): trimmed, 1-128 printable
/// ASCII bytes, no space. It has no stream operator and no formatter, so it
/// cannot reach a log by accident; describe() prints "<redacted>". The
/// Network holds it and attaches it as X-Api-Key to USGS requests only.
/// reveal() is called in two places: there, and app::SecretStore's write
/// to the keychain or its owner-only file.
class ApiKey {
 public:
  static constexpr std::size_t max_bytes = 128;

  [[nodiscard]] static std::expected<ApiKey, ApiKeyError> make(
      std::string_view text);

  /// The key itself, for the request header.
  [[nodiscard]] std::string_view reveal() const& noexcept { return key_; }
  [[nodiscard]] std::string_view reveal() const&& = delete;

  friend bool operator==(const ApiKey&, const ApiKey&) = default;

 private:
  explicit ApiKey(std::string key) : key_{std::move(key)} {}

  std::string key_;
};

}  // namespace mov::providers
