// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <ranges>
#include <utility>
#include <vector>

namespace mov::core {

/// The elements of `range`, in order, in a vector: one pass, with one
/// allocation when `range` is sized. Use it instead of
/// `std::ranges::to<std::vector>`, which on the library floor does neither
/// reliably: libstdc++ 14's vector has no from_range constructor, so a
/// `transform` view (input iterators) is appended without a reserve, and
/// libc++ (like MSVC's STL and libstdc++ 15) walks a forward `filter` view
/// twice, once to count it. Elements are moved from a range of rvalues
/// (a `transform` that returns by value, or one that returns std::move).
template <std::ranges::input_range R>
[[nodiscard]] constexpr auto to_vector(R&& range)
    -> std::vector<std::ranges::range_value_t<R>> {
  std::vector<std::ranges::range_value_t<R>> out;
  if constexpr (std::ranges::sized_range<R>) {
    out.reserve(static_cast<std::size_t>(std::ranges::size(range)));
  }
  for (auto&& element : std::forward<R>(range)) {
    out.push_back(std::forward<decltype(element)>(element));
  }
  return out;
}

}  // namespace mov::core
