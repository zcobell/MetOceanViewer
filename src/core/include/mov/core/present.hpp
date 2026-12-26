// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

namespace mov::core {

namespace detail {

template <class T>
inline constexpr bool is_optional = false;
template <class T>
inline constexpr bool is_optional<std::optional<T>> = true;

}  // namespace detail

/// The values of the optionals in `range` that have one, in order (Haskell's
/// catMaybes). Over a `transform` that returns an optional it maps and filters
/// in one pass (mapMaybe); `filter` between two `transform`s would call the
/// function twice for each value it keeps. Values are moved from a range of
/// rvalues.
template <std::ranges::input_range R>
  requires detail::is_optional<std::ranges::range_value_t<R>>
[[nodiscard]] constexpr auto present(R&& range)
    -> std::vector<typename std::ranges::range_value_t<R>::value_type> {
  std::vector<typename std::ranges::range_value_t<R>::value_type> out;
  for (auto&& element : std::forward<R>(range)) {
    if (element) {
      out.push_back(*std::forward<decltype(element)>(element));
    }
  }
  return out;
}

}  // namespace mov::core
