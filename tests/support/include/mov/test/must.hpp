// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>
#include <stdexcept>
#include <utility>

namespace mov::test {

/// The value `value` holds; throws std::logic_error (a failed test case)
/// when it holds none. A checked unwrap that clang-tidy's
/// bugprone-unchecked-optional-access can follow, which REQUIRE is not.
template <class T>
[[nodiscard]] constexpr T must(std::optional<T> value) {
  if (value) {
    return *std::move(value);
  }
  throw std::logic_error{"mov::test::must: no value"};
}

}  // namespace mov::test
