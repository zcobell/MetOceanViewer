// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <ranges>
#include <utility>

namespace mov::core {

/// The sum of the sizes (`std::ranges::size`) of the elements of `parts`:
/// what flattening them holds, for a reserve before a join. Pass
/// `map | std::views::values` for the elements of a map.
template <std::ranges::input_range R>
  requires requires(std::ranges::range_reference_t<R> part) {
    std::ranges::size(part);
  }
[[nodiscard]] constexpr std::size_t total_size(R&& parts) {
  return std::ranges::fold_left(
      std::forward<R>(parts) | std::views::transform([](const auto& part) {
        return static_cast<std::size_t>(std::ranges::size(part));
      }),
      std::size_t{0}, std::plus<>{});
}

}  // namespace mov::core
