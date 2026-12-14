// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cassert>
#include <cstddef>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/core/to_vector.hpp"

namespace mov::core {

/// The elements of `values` at `indices`, in the order of `indices` (APL's
/// `values[indices]`), copied into a vector: one pass over `indices`, with
/// one allocation when it is sized. An index may repeat; each is below
/// `std::ranges::size(values)` (asserted). To keep the gathered elements in
/// place, assign the result back: the indices may be any permutation, so
/// the gather cannot write over its own input.
template <std::ranges::random_access_range R, std::ranges::input_range I>
  requires std::ranges::sized_range<R>
[[nodiscard]] constexpr auto gather(const R& values, I&& indices)
    -> std::vector<std::ranges::range_value_t<R>> {
  return to_vector(
      std::forward<I>(indices) |
      std::views::transform([&values](std::size_t i) {
        assert(i < std::ranges::size(values));
        return std::ranges::begin(
            values)[static_cast<std::ranges::range_difference_t<const R>>(i)];
      }));
}

}  // namespace mov::core
