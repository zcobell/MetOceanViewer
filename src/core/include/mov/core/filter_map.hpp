// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <functional>
#include <optional>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

namespace mov::core {

namespace detail {

/// T of std::optional<T>, and of nothing else: a std::expected would lose its
/// error without a word (traverse keeps it).
template <class O>
struct OptionalValue;
template <class T>
struct OptionalValue<std::optional<T>> {
  using type = T;
};

/// T, where F returns std::optional<T> for an element of R.
template <class R, class F>
using FilterMapped = typename OptionalValue<std::remove_cvref_t<
    std::invoke_result_t<F&, std::ranges::range_reference_t<R>>>>::type;

}  // namespace detail

/// What `f` makes of the elements of `range`, in order, without those it
/// makes nothing of (Rust's filter_map, Haskell's mapMaybe). `f` returns
/// `std::optional<T>`, no other fallible type, and is called once per element;
/// the result is a `std::vector<T>`. A `transform` before a `filter` would call
/// `f` twice for every element kept. A member that is an optional is an `f`
/// too: `filter_map(frames, &Frame::gpu_ms)`.
template <std::ranges::input_range R, class F>
[[nodiscard]] constexpr auto filter_map(R&& range, F f)
    -> std::vector<detail::FilterMapped<R, F>> {
  std::vector<detail::FilterMapped<R, F>> out;
  for (auto&& element : std::forward<R>(range)) {
    if (auto found = std::invoke(f, std::forward<decltype(element)>(element))) {
      out.push_back(*std::move(found));
    }
  }
  return out;
}

/// What `f` makes of the first element it makes something of, or nullopt when
/// there is none (Rust's find_map). `f` is as filter_map's and is called no
/// further than that element.
template <std::ranges::input_range R, class F>
[[nodiscard]] constexpr auto find_map(R&& range, F f)
    -> std::optional<detail::FilterMapped<R, F>> {
  for (auto&& element : std::forward<R>(range)) {
    if (auto found = std::invoke(f, std::forward<decltype(element)>(element))) {
      return found;
    }
  }
  return std::nullopt;
}

}  // namespace mov::core
