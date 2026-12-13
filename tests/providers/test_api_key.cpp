// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The USGS API key (docs/providers-design.md §8).

#include <catch2/catch_test_macros.hpp>
#include <string>

#include "mov/providers/api_key.hpp"
#include "mov/providers/describe.hpp"

using mov::providers::ApiKey;
using mov::providers::ApiKeyError;

TEST_CASE("an API key is 1-128 printable ASCII bytes, trimmed",
          "[providers][key]") {
  const auto key = ApiKey::make("  abcDEF0123456789  \n");
  REQUIRE(key);
  CHECK(key->reveal() == "abcDEF0123456789");
  CHECK(ApiKey::make("") == std::unexpected{ApiKeyError::empty});
  CHECK(ApiKey::make(" \t ") == std::unexpected{ApiKeyError::empty});
  CHECK(ApiKey::make(std::string(129, 'k')) ==
        std::unexpected{ApiKeyError::too_long});
  CHECK(ApiKey::make(std::string(128, 'k')).has_value());
  CHECK(ApiKey::make("ab cd") == std::unexpected{ApiKeyError::not_printable});
  CHECK(ApiKey::make("ab\x01") == std::unexpected{ApiKeyError::not_printable});
  CHECK(ApiKey::make("\xC3\xA9t\xC3\xA9") ==
        std::unexpected{ApiKeyError::not_printable});
}

TEST_CASE("an API key is never described", "[providers][key][L11]") {
  const auto key = ApiKey::make("secret-key-123");
  REQUIRE(key);
  CHECK(mov::providers::describe(*key) == "<redacted>");
}
