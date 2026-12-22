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
  STATIC_REQUIRE(mov::core::index_of_type<Three, float> == Three::size);
  STATIC_REQUIRE(mov::core::index_of_type<TypeList<>, int> == 0);
  // The first place of a type listed twice.
  STATIC_REQUIRE(mov::core::index_of_type<TypeList<char, int, int>, int> == 1);

  STATIC_REQUIRE(std::is_same_v<mov::core::type_at<Three, 0>, int>);
  STATIC_REQUIRE(std::is_same_v<mov::core::type_at<Three, 2>, double>);

  STATIC_REQUIRE(mov::core::listed_in<char, Three>);
  STATIC_REQUIRE_FALSE(mov::core::listed_in<float, Three>);
  STATIC_REQUIRE_FALSE(mov::core::listed_in<int, TypeList<>>);

  STATIC_REQUIRE(sizes_in_order<Three>() ==
                 std::array{sizeof(int), sizeof(char), sizeof(double)});
  STATIC_REQUIRE(sizes_in_order<TypeList<>>().empty());
}
