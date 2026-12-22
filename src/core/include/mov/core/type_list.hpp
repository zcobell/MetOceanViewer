// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <tuple>

/// A list of types written once and read everywhere a set of types is
/// enumerated: a provider list (decision 105, docs/rearchitecture-plan.md
/// section 6) from which the variants, tuples and loops over the providers
/// are derived, so a new provider is one more entry, not an edit at each.
namespace mov::core {

template <class... T>
struct TypeList {
  static constexpr std::size_t size = sizeof...(T);
};

namespace detail {

template <class L, template <class...> class To>
struct ApplyTypes;
template <class... T, template <class...> class To>
struct ApplyTypes<TypeList<T...>, To> {
  using type = To<T...>;
};

template <class L, template <class> class F>
struct MapTypes;
template <class... T, template <class> class F>
struct MapTypes<TypeList<T...>, F> {
  using type = TypeList<F<T>...>;
};

template <class L, class... Back>
struct AppendTypes;
template <class... T, class... Back>
struct AppendTypes<TypeList<T...>, Back...> {
  using type = TypeList<T..., Back...>;
};

template <class L, class U>
struct IndexOfType;
template <class... T, class U>
struct IndexOfType<TypeList<T...>, U> {
  static consteval std::size_t find() {
    constexpr std::array<bool, sizeof...(T)> same{std::same_as<T, U>...};
    return static_cast<std::size_t>(std::ranges::find(same, true) -
                                    same.begin());
  }
  static constexpr std::size_t value = find();
};

}  // namespace detail

/// `To<T...>` of `TypeList<T...>`: `apply_types<L, std::variant>`.
template <class L, template <class...> class To>
using apply_types = typename detail::ApplyTypes<L, To>::type;

/// `TypeList<F<T>...>` of `TypeList<T...>`.
template <class L, template <class> class F>
using map_types = typename detail::MapTypes<L, F>::type;

/// `TypeList<T..., Back...>` of `TypeList<T...>`.
template <class L, class... Back>
using append_types = typename detail::AppendTypes<L, Back...>::type;

/// The place of U in L, counted from 0; L::size when U is not listed.
template <class L, class U>
inline constexpr std::size_t index_of_type = detail::IndexOfType<L, U>::value;

/// The type at place I of L (I < L::size).
template <class L, std::size_t I>
using type_at = std::tuple_element_t<I, apply_types<L, std::tuple>>;

/// Whether L lists U: `template <listed_in<L> U>`.
template <class U, class L>
concept listed_in = index_of_type<L, U> < L::size;

/// Calls `f.template operator()<T>()` for each T of the list, in order.
template <class... T, class F>
constexpr void for_each_type(TypeList<T...> /*list*/, F&& f) {
  (f.template operator()<T>(), ...);
}

}  // namespace mov::core
