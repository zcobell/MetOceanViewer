// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <tuple>
#include <type_traits>

/// A list of types written once and read everywhere a set of types is
/// enumerated: a provider list (decision 105, docs/rearchitecture-plan.md
/// section 6; docs/adding-a-network.md) from which the variants, tuples and
/// loops over the providers are derived, so a new provider is one more entry,
/// not an edit at each.
namespace mov::core {

template <class... T>
struct TypeList {
  static constexpr std::size_t size = sizeof...(T);
};

namespace detail {

template <class L>
inline constexpr bool is_type_list = false;
template <class... T>
inline constexpr bool is_type_list<TypeList<T...>> = true;

}  // namespace detail

/// A TypeList.
template <class L>
concept type_list = detail::is_type_list<L>;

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

template <class L, class... Back>
struct AppendList;
template <class... T, class... Back>
struct AppendList<TypeList<T...>, TypeList<Back...>> {
  using type = TypeList<T..., Back...>;
};

template <class L, template <class> class Pred>
struct FilterTypes;
template <template <class> class Pred>
struct FilterTypes<TypeList<>, Pred> {
  using type = TypeList<>;
};
template <class First, class... Rest, template <class> class Pred>
struct FilterTypes<TypeList<First, Rest...>, Pred> {
  using type = typename AppendList<
      std::conditional_t<Pred<First>::value, TypeList<First>, TypeList<>>,
      typename FilterTypes<TypeList<Rest...>, Pred>::type>::type;
};

template <class L, class U>
struct CountOfType;
template <class... T, class U>
struct CountOfType<TypeList<T...>, U> {
  static constexpr std::size_t value =
      (std::size_t{0} + ... + (std::same_as<T, U> ? 1U : 0U));
};

template <class L>
struct AllUnique;
template <class... T>
struct AllUnique<TypeList<T...>> {
  static constexpr bool value =
      ((CountOfType<TypeList<T...>, T>::value == 1) and ...);
};

template <class L, class U>
struct IndexOfType;
template <class... T, class U>
struct IndexOfType<TypeList<T...>, U> {
  static_assert(CountOfType<TypeList<T...>, U>::value == 1,
                "index_of_type: the type must be listed exactly once");
  static consteval std::size_t find() {
    constexpr std::array<bool, sizeof...(T)> same{std::same_as<T, U>...};
    return static_cast<std::size_t>(std::ranges::find(same, true) -
                                    same.begin());
  }
  static constexpr std::size_t value = find();
};

}  // namespace detail

/// `To<T...>` of `TypeList<T...>`: `apply_types<L, std::variant>`.
template <type_list L, template <class...> class To>
using apply_types = typename detail::ApplyTypes<L, To>::type;

/// `TypeList<F<T>...>` of `TypeList<T...>`.
template <type_list L, template <class> class F>
using map_types = typename detail::MapTypes<L, F>::type;

/// `TypeList<T..., Back...>` of `TypeList<T...>`.
template <type_list L, class... Back>
using append_types = typename detail::AppendTypes<L, Back...>::type;

/// Those T of `TypeList<T...>` for which `Pred<T>::value`, in their order.
template <type_list L, template <class> class Pred>
using filter_types = typename detail::FilterTypes<L, Pred>::type;

/// How many times L lists U.
template <type_list L, class U>
inline constexpr std::size_t count_of_type = detail::CountOfType<L, U>::value;

/// Whether L lists each of its types once: checked where each provider list
/// is declared, so index_of_type and listed_in have one answer per type.
template <type_list L>
inline constexpr bool all_unique = detail::AllUnique<L>::value;

/// Whether L lists U, exactly once: `template <listed_in<L> U>`.
template <class U, class L>
concept listed_in = type_list<L> and count_of_type<L, U> == 1;

/// The place of U in L, counted from 0. U must be listed exactly once (a
/// static_assert says so otherwise): there is no "not found" value.
template <type_list L, class U>
inline constexpr std::size_t index_of_type = detail::IndexOfType<L, U>::value;

/// The type at place I of L.
template <type_list L, std::size_t I>
  requires(I < L::size)
using type_at = std::tuple_element_t<I, apply_types<L, std::tuple>>;

/// Calls `f.template operator()<T>()` for each T of the list, in order.
template <class... T, class F>
constexpr void for_each_type(TypeList<T...> /*list*/, [[maybe_unused]] F f) {
  (f.template operator()<T>(), ...);
}

/// Whether `f.template operator()<T>()` is true for every T of the list:
/// an `and` fold, so it stops at the first false one; true for no type.
template <class... T, class F>
[[nodiscard]] constexpr bool all_of_types(TypeList<T...> /*list*/,
                                          [[maybe_unused]] F f) {
  return (static_cast<bool>(f.template operator()<T>()) and ...);
}

/// Whether `f.template operator()<T>()` is true for some T of the list: an
/// `or` fold, so it stops at the first true one; false for no type.
template <class... T, class F>
[[nodiscard]] constexpr bool any_of_types(TypeList<T...> /*list*/,
                                          [[maybe_unused]] F f) {
  return (static_cast<bool>(f.template operator()<T>()) or ...);
}

}  // namespace mov::core
