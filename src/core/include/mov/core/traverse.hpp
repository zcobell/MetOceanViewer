// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <expected>
#include <functional>
#include <optional>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

namespace mov::core {

namespace detail {

/// What traverse needs of a fallible result: its value's type, the type of
/// all the values, and how one failure is the failure of them all.
template <class R>
struct Fallible;
template <class T, class E>
struct Fallible<std::expected<T, E>> {
  using value = T;
  using all = std::expected<std::vector<T>, E>;
  static constexpr all failure(std::expected<T, E>&& one) {
    return std::unexpected{std::move(one).error()};
  }
};
template <class T>
struct Fallible<std::optional<T>> {
  using value = T;
  using all = std::optional<std::vector<T>>;
  static constexpr all failure(const std::optional<T>& /*one*/) {
    return std::nullopt;
  }
};

template <class R, class F>
using TraverseParts = Fallible<std::remove_cvref_t<
    std::invoke_result_t<F&, std::ranges::range_reference_t<R>>>>;

}  // namespace detail

/// `f` applied to every element of `range`, in order, and the results
/// collected; the first error ends the walk and is the result (Haskell's
/// traverse over Either, plan decision 47). `f` returns
/// `std::expected<T, E>`; the result is `std::expected<std::vector<T>, E>`.
/// The same over `std::optional`: one nullopt ends the walk and is the result
/// (to leave the nullopts out instead, filter_map).
/// Reserves when `range` is sized, so pass a bounded `views::iota` (or a
/// `views::zip` with one) to walk positions. There is deliberately no
/// for-each variant: a fallible loop without results stays a loop.
template <std::ranges::input_range R, class F>
[[nodiscard]] constexpr auto traverse(R&& range, F f) ->
    typename detail::TraverseParts<R, F>::all {
  using Parts = detail::TraverseParts<R, F>;
  std::vector<typename Parts::value> out;
  if constexpr (std::ranges::sized_range<R>) {
    out.reserve(std::ranges::size(range));
  }
  for (auto&& element : std::forward<R>(range)) {
    auto result = std::invoke(f, std::forward<decltype(element)>(element));
    if (not result) {
      return Parts::failure(std::move(result));
    }
    out.push_back(*std::move(result));
  }
  return out;
}

}  // namespace mov::core
