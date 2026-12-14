// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <expected>
#include <functional>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

namespace mov::core {

namespace detail {

template <class R>
struct ExpectedParts;
template <class T, class E>
struct ExpectedParts<std::expected<T, E>> {
  using value = T;
  using error = E;
};

template <class R, class F>
using TraverseParts = ExpectedParts<std::remove_cvref_t<
    std::invoke_result_t<F&, std::ranges::range_reference_t<R>>>>;

}  // namespace detail

/// `f` applied to every element of `range`, in order, and the results
/// collected; the first error ends the walk and is the result (Haskell's
/// traverse over Either, plan decision 47). `f` returns
/// `std::expected<T, E>`; the result is `std::expected<std::vector<T>, E>`.
/// Reserves when `range` is sized, so pass a bounded `views::iota` (or a
/// `views::zip` with one) to walk positions. There is deliberately no
/// for-each variant: a fallible loop without results stays a loop.
template <std::ranges::input_range R, class F>
[[nodiscard]] constexpr auto traverse(R&& range, F&& f)
    -> std::expected<std::vector<typename detail::TraverseParts<R, F>::value>,
                     typename detail::TraverseParts<R, F>::error> {
  using Parts = detail::TraverseParts<R, F>;
  std::vector<typename Parts::value> out;
  if constexpr (std::ranges::sized_range<R>) {
    out.reserve(std::ranges::size(range));
  }
  for (auto&& element : range) {
    auto result = std::invoke(f, std::forward<decltype(element)>(element));
    if (not result) {
      return std::unexpected{std::move(result).error()};
    }
    out.push_back(*std::move(result));
  }
  return out;
}

}  // namespace mov::core
