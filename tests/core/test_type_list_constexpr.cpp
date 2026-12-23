// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <optional>
#include <tuple>
#include <type_traits>
#include <variant>

#include "mov/core/type_list.hpp"

namespace {

using mov::core::TypeList;
using Three = TypeList<int, char, double>;

template <class T>
using Maybe = std::optional<T>;

/// The sizes of the types for_each_type visits, in its order.
template <class L>
constexpr std::array<std::size_t, L::size> sizes_in_order() {
  std::array<std::size_t, L::size> sizes{};
  std::size_t i = 0;
  mov::core::for_each_type(L{}, [&]<class T>() { sizes[i++] = sizeof(T); });
  return sizes;
}

}  // namespace

TEST_CASE("a type list gives its variants, tuples and places",
          "[core][type-list]") {
  STATIC_REQUIRE(Three::size == 3);
  STATIC_REQUIRE(TypeList<>::size == 0);
  STATIC_REQUIRE(std::is_same_v<mov::core::apply_types<Three, std::variant>,
                                std::variant<int, char, double>>);
  STATIC_REQUIRE(
      std::is_same_v<mov::core::map_types<Three, Maybe>,
                     TypeList<std::optional<int>, std::optional<char>,
                              std::optional<double>>>);
  STATIC_REQUIRE(std::is_same_v<mov::core::append_types<Three, float>,
                                TypeList<int, char, double, float>>);
  STATIC_REQUIRE(std::is_same_v<mov::core::apply_types<TypeList<>, std::tuple>,
                                std::tuple<>>);

  STATIC_REQUIRE(mov::core::index_of_type<Three, int> == 0);
  STATIC_REQUIRE(mov::core::index_of_type<Three, double> == 2);
  // A type not listed, or listed twice, has no place: index_of_type does not
  // compile for it (a static_assert names the rule).

  STATIC_REQUIRE(std::is_same_v<mov::core::type_at<Three, 0>, int>);
  STATIC_REQUIRE(std::is_same_v<mov::core::type_at<Three, 2>, double>);

  STATIC_REQUIRE(mov::core::listed_in<char, Three>);
  STATIC_REQUIRE_FALSE(mov::core::listed_in<float, Three>);
  STATIC_REQUIRE_FALSE(mov::core::listed_in<int, TypeList<>>);
  STATIC_REQUIRE_FALSE(mov::core::listed_in<int, TypeList<char, int, int>>);
  STATIC_REQUIRE_FALSE(mov::core::listed_in<int, std::tuple<int>>);

  STATIC_REQUIRE(mov::core::count_of_type<TypeList<char, int, int>, int> == 2);
  STATIC_REQUIRE(mov::core::count_of_type<Three, float> == 0);
  STATIC_REQUIRE(mov::core::all_unique<Three>);
  STATIC_REQUIRE(mov::core::all_unique<TypeList<>>);
  STATIC_REQUIRE_FALSE(mov::core::all_unique<TypeList<char, int, char>>);

  STATIC_REQUIRE(mov::core::type_list<Three>);
  STATIC_REQUIRE_FALSE(mov::core::type_list<std::tuple<int>>);

  STATIC_REQUIRE(sizes_in_order<Three>() ==
                 std::array{sizeof(int), sizeof(char), sizeof(double)});
  STATIC_REQUIRE(sizes_in_order<TypeList<>>().empty());
}

TEST_CASE("all_of_types and any_of_types fold a predicate over the list",
          "[core][type-list]") {
  constexpr auto small = []<class T>() { return sizeof(T) <= sizeof(int); };
  STATIC_REQUIRE_FALSE(mov::core::all_of_types(Three{}, small));
  STATIC_REQUIRE(mov::core::all_of_types(TypeList<char, int>{}, small));
  STATIC_REQUIRE(mov::core::all_of_types(TypeList<>{}, small));
  STATIC_REQUIRE(mov::core::any_of_types(Three{}, small));
  STATIC_REQUIRE_FALSE(mov::core::any_of_types(TypeList<double>{}, small));
  STATIC_REQUIRE_FALSE(mov::core::any_of_types(TypeList<>{}, small));
}

TEST_CASE("any_of_types stops at the first true one", "[core][type-list]") {
  STATIC_REQUIRE([] {
    std::size_t asked = 0;
    const bool found = mov::core::any_of_types(Three{}, [&]<class T>() {
      ++asked;
      return std::is_same_v<T, char>;
    });
    return found and asked == 2;
  }());
}
