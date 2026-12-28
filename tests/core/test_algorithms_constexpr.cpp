// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// STATIC_REQUIRE checks for core's named algorithms: traverse,
// indexed_by_enumerator, ascii::decode_decimal, utf8_decode,
// detail::inverse_permutation, joined, total_size, to_vector, filter_map and
// find_map.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

#include "mov/core/ascii.hpp"
#include "mov/core/enum_table.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/gather.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/tide/positions.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/total_size.hpp"
#include "mov/core/traverse.hpp"
#include "mov/core/utf8.hpp"

namespace {

using mov::core::utf8_decode;
using mov::core::Utf8Sequence;

// ---- traverse
// ----------------------------------------------------------------

constexpr std::expected<int, std::size_t> halve(int v) {
  if (v % 2 != 0) {
    return std::unexpected{static_cast<std::size_t>(v)};
  }
  return v / 2;
}

constexpr bool traverse_collects_in_order() {
  const std::array values{2, 4, 6};
  const auto halves = mov::core::traverse(values, halve);
  return halves and *halves == std::vector{1, 2, 3};
}

constexpr bool traverse_returns_the_first_error() {
  int calls = 0;
  const auto counted = [&calls](int v) {
    ++calls;
    return halve(v);
  };
  const std::array values{2, 3, 4, 5};
  const auto halves = mov::core::traverse(values, counted);
  // 3 is the first odd value; 4 and 5 are never looked at.
  return not halves and halves.error() == 3 and calls == 2;
}

constexpr bool traverse_of_nothing_is_empty() {
  const auto halves = mov::core::traverse(std::vector<int>{}, halve);
  return halves and halves->empty();
}

constexpr std::optional<int> root(int v) {
  switch (v) {
    case 1:
      return 1;
    case 4:
      return 2;
    default:
      return std::nullopt;
  }
}

constexpr bool traverse_stops_at_a_nullopt() {
  int calls = 0;
  const auto counted = [&calls](int v) {
    ++calls;
    return root(v);
  };
  const std::array values{4, 3, 1};
  return not mov::core::traverse(values, counted) and calls == 2;
}

constexpr bool traverse_walks_a_bounded_iota() {
  const auto halves = mov::core::traverse(
      std::views::iota(std::size_t{0}, std::size_t{3}),
      [](std::size_t i) { return halve(static_cast<int>(2 * i)); });
  return halves and *halves == std::vector{0, 1, 2};
}

// ---- filter_map
// --------------------------------------------------------------

constexpr std::optional<int> half_of_even(int v) {
  return v % 2 == 0 ? std::optional{v / 2} : std::nullopt;
}

constexpr bool filter_map_calls_once_per_element() {
  int calls = 0;
  const auto halves = mov::core::filter_map(std::array{1, 2, 3, 4}, [&](int v) {
    ++calls;
    return half_of_even(v);
  });
  return halves == std::vector{1, 2} and calls == 4;
}

constexpr bool find_map_stops_at_the_first() {
  int calls = 0;
  const auto half = mov::core::find_map(std::array{1, 2, 3, 4}, [&](int v) {
    ++calls;
    return half_of_even(v);
  });
  return half == std::optional{1} and calls == 2;
}

template <class F>
concept FilterMaps =
    requires(std::array<int, 2> r, F f) { mov::core::filter_map(r, f); };
// An expected's error would be lost: traverse is for those.
static_assert(FilterMaps<decltype(&half_of_even)>);
static_assert(not FilterMaps<decltype(&halve)>);

struct Reading {
  std::optional<int> value;
};

// ---- indexed_by_enumerator
// ---------------------------------------------------

enum class Colour : std::uint8_t { red, green, blue };

struct ColourRow {
  Colour colour;
  std::string_view name;
};

constexpr std::array<ColourRow, 3> colour_rows{{
    {.colour = Colour::red, .name = "red"},
    {.colour = Colour::green, .name = "green"},
    {.colour = Colour::blue, .name = "blue"},
}};

constexpr std::array<ColourRow, 3> swapped_rows{{
    {.colour = Colour::red, .name = "red"},
    {.colour = Colour::blue, .name = "blue"},
    {.colour = Colour::green, .name = "green"},
}};

constexpr std::array<ColourRow, 2> short_rows{{
    {.colour = Colour::red, .name = "red"},
    {.colour = Colour::green, .name = "green"},
}};

constexpr std::array<ColourRow, 2> late_start_rows{{
    {.colour = Colour::green, .name = "green"},
    {.colour = Colour::blue, .name = "blue"},
}};

// ---- joined
// ------------------------------------------------------------------

constexpr bool joins(const std::vector<std::string>& parts,
                     std::string_view expected) {
  return mov::core::joined(parts, ", ") == expected;
}

}  // namespace

TEST_CASE("traverse maps in order and stops at the first error",
          "[core][algorithms][constexpr]") {
  STATIC_REQUIRE(traverse_collects_in_order());
  STATIC_REQUIRE(traverse_returns_the_first_error());
  STATIC_REQUIRE(traverse_of_nothing_is_empty());
  STATIC_REQUIRE(traverse_walks_a_bounded_iota());
  STATIC_REQUIRE(mov::core::traverse(std::array{1, 4, 1}, root) ==
                 std::optional{std::vector{1, 2, 1}});
  STATIC_REQUIRE(mov::core::traverse(std::vector<int>{}, root) ==
                 std::optional{std::vector<int>{}});
  STATIC_REQUIRE(traverse_stops_at_a_nullopt());
}

TEST_CASE("indexed_by_enumerator checks that row i is enumerator i",
          "[core][algorithms][constexpr]") {
  STATIC_REQUIRE(
      mov::core::indexed_by_enumerator(colour_rows, &ColourRow::colour));
  STATIC_REQUIRE(
      not mov::core::indexed_by_enumerator(swapped_rows, &ColourRow::colour));
  // A missing last row is not the predicate's to see: callers add the size
  // check.
  STATIC_REQUIRE(
      mov::core::indexed_by_enumerator(short_rows, &ColourRow::colour));
  STATIC_REQUIRE(not mov::core::indexed_by_enumerator(late_start_rows,
                                                      &ColourRow::colour));
  STATIC_REQUIRE(mov::core::indexed_by_enumerator(
      std::array{Colour::red, Colour::green, Colour::blue}));
  STATIC_REQUIRE(mov::core::indexed_by_enumerator(std::array<Colour, 0>{}));
}

TEST_CASE("ascii::decode_decimal is the value of a digit run",
          "[core][algorithms][constexpr]") {
  using mov::core::ascii::decode_decimal;
  STATIC_REQUIRE(decode_decimal("") == 0);
  STATIC_REQUIRE(decode_decimal("0") == 0);
  STATIC_REQUIRE(decode_decimal("007") == 7);
  STATIC_REQUIRE(decode_decimal("2026") == 2026);
  STATIC_REQUIRE(decode_decimal("999999999") == 999'999'999);
}

TEST_CASE("ascii::trim_if drops what the predicate names at both ends",
          "[core][algorithms][constexpr]") {
  using mov::core::ascii::trim_if;
  const auto dash = [](char c) { return c == '-'; };
  STATIC_REQUIRE(trim_if("--a-b-", dash) == "a-b");
  STATIC_REQUIRE(trim_if("---", dash).empty());
  STATIC_REQUIRE(trim_if(" -a ", dash) == " -a ");
  STATIC_REQUIRE(mov::core::ascii::trim(" \ta b\n") == "a b");
}

TEST_CASE("ascii::next_word walks the words between separators",
          "[core][algorithms][constexpr]") {
  using mov::core::ascii::next_word;
  STATIC_REQUIRE([] {
    const auto separates = [](char c) { return c == ',' or c == ';'; };
    std::string_view rest = ",a b;;c,";
    return next_word(rest, separates) == "a b" and rest == ";;c," and
           next_word(rest, separates) == "c" and
           not next_word(rest, separates) and rest.empty();
  }());
  STATIC_REQUIRE([] {
    std::string_view rest = " \tx \n";
    return next_word(rest) == "x" and not next_word(rest);
  }());
}

TEST_CASE("ascii::collapsed puts one space between words, none at the ends",
          "[core][algorithms][constexpr]") {
  using mov::core::ascii::collapsed;
  STATIC_REQUIRE(collapsed("").empty());
  STATIC_REQUIRE(collapsed(" \t ").empty());
  STATIC_REQUIRE(collapsed("m") == "m");
  STATIC_REQUIRE(collapsed("  ft \t above  sill ") == "ft above sill");
  STATIC_REQUIRE(collapsed("--a-, b", [](char c) {
                   return not mov::core::ascii::is_alnum(c);
                 }) == "a b");
}

TEST_CASE("utf8_decode gives the code point and length of a sequence",
          "[core][algorithms][constexpr]") {
  STATIC_REQUIRE(utf8_decode("A") ==
                 Utf8Sequence{.code_point = U'A', .length = 1});
  STATIC_REQUIRE(utf8_decode("\xC2\xB0"
                             "C") ==
                 Utf8Sequence{.code_point = 0xB0, .length = 2});  // degree
  STATIC_REQUIRE(utf8_decode("\xE2\x80\xAE") ==
                 Utf8Sequence{.code_point = 0x202E, .length = 3});  // RLO
  STATIC_REQUIRE(utf8_decode("\xF0\x9F\x8C\x8A") ==
                 Utf8Sequence{.code_point = 0x1F30A, .length = 4});
  STATIC_REQUIRE(utf8_decode("\xF4\x8F\xBF\xBF") ==
                 Utf8Sequence{.code_point = 0x10FFFF, .length = 4});
  // Ill-formed: empty, stray continuation, overlong, surrogate, above
  // U+10FFFF, truncated.
  STATIC_REQUIRE(not utf8_decode(""));
  STATIC_REQUIRE(not utf8_decode("\x80"));
  STATIC_REQUIRE(not utf8_decode("\xC0\x80"));
  STATIC_REQUIRE(not utf8_decode("\xE0\x80\x80"));
  STATIC_REQUIRE(not utf8_decode("\xED\xA0\x80"));
  STATIC_REQUIRE(not utf8_decode("\xF5\x80\x80\x80"));
  STATIC_REQUIRE(not utf8_decode("\xE2\x80"));
  STATIC_REQUIRE(not utf8_decode("\xE2\x80\x41"));
  STATIC_REQUIRE(mov::core::utf8_sequence_length("") == 0);
}

TEST_CASE("inverse_permutation inverts sorted_index",
          "[core][algorithms][constexpr]") {
  using mov::core::detail::inverse_permutation;
  STATIC_REQUIRE(inverse_permutation(std::vector<std::size_t>{2, 0, 1}, 3) ==
                 std::vector<std::size_t>{1, 2, 0});
  STATIC_REQUIRE(inverse_permutation(std::vector<std::size_t>{}, 0).empty());
  // A subsequence: positions it does not hold map to 0.
  STATIC_REQUIRE(inverse_permutation(std::vector<std::size_t>{3, 1}, 4) ==
                 std::vector<std::size_t>{0, 1, 0, 0});
  STATIC_REQUIRE([] {
    const std::array keys{30, 10, 20, 10};
    const auto order = mov::core::detail::sorted_index(
        keys.size(), [&](std::size_t i) { return keys.at(i); });
    const auto rank = inverse_permutation(order, keys.size());
    return std::ranges::all_of(
        std::views::iota(std::size_t{0}, order.size()),
        [&](std::size_t k) { return rank[order[k]] == k; });
  }());
}

TEST_CASE("joined puts the separator between neighbours only",
          "[core][algorithms][constexpr]") {
  STATIC_REQUIRE(joins({}, ""));
  STATIC_REQUIRE(joins({"a"}, "a"));
  STATIC_REQUIRE(joins({"a", "b", "c"}, "a, b, c"));
  // An empty first element still gets its separator (the hand-written joins
  // keyed "first" on out.empty() and dropped it).
  STATIC_REQUIRE(joins({"", "a"}, ", a"));
  STATIC_REQUIRE(joins({"a", "", "b"}, "a, , b"));
  STATIC_REQUIRE([] {
    std::string out = "prefix: ";
    mov::core::append_joined(out, std::array<std::string_view, 2>{"x", "y"},
                             "/");
    return out == "prefix: x/y";
  }());
  STATIC_REQUIRE(mov::core::joined(
                     std::views::iota(1, 4), "+", [](std::string& out, int i) {
                       out.append(static_cast<std::size_t>(i), 'y');
                     }) == "y+yy+yyy");
  STATIC_REQUIRE(mov::core::joined(
                     std::views::iota(1, 4) | std::views::transform([](int i) {
                       return std::string(static_cast<std::size_t>(i), 'z');
                     }),
                     ",") == "z,zz,zzz");
}

TEST_CASE("total_size sums the sizes of the parts",
          "[core][algorithms][constexpr]") {
  using mov::core::total_size;
  STATIC_REQUIRE(total_size(std::vector<std::vector<int>>{}) == 0);
  STATIC_REQUIRE(
      total_size(std::vector<std::vector<int>>{{1, 2}, {}, {3, 4, 5}}) == 5);
  STATIC_REQUIRE(total_size(std::array<std::string_view, 2>{"ab", "cde"}) == 5);
}

TEST_CASE("to_vector collects a range in order",
          "[core][algorithms][constexpr]") {
  using mov::core::to_vector;
  STATIC_REQUIRE(to_vector(std::views::iota(0, 3)) == std::vector{0, 1, 2});
  STATIC_REQUIRE(
      to_vector(std::array{1, 2, 3, 4} |
                std::views::filter([](int v) { return v % 2 == 0; }) |
                std::views::transform([](int v) { return 10 * v; })) ==
      std::vector{20, 40});
  STATIC_REQUIRE(to_vector(std::vector<int>{}).empty());
}

TEST_CASE("find_map gives the first thing f makes",
          "[core][algorithms][constexpr]") {
  using mov::core::find_map;
  STATIC_REQUIRE(find_map_stops_at_the_first());
  STATIC_REQUIRE(find_map(std::vector<int>{}, half_of_even) == std::nullopt);
  STATIC_REQUIRE(find_map(std::array{1, 3}, half_of_even) == std::nullopt);
  STATIC_REQUIRE(find_map(std::views::iota(5, 9), half_of_even) ==
                 std::optional{3});
  STATIC_REQUIRE(find_map(std::array{Reading{.value = std::nullopt},
                                     Reading{.value = 7}, Reading{.value = 8}},
                          &Reading::value) == std::optional{7});
}

TEST_CASE("filter_map keeps what f makes of the elements, in order",
          "[core][algorithms][constexpr]") {
  using mov::core::filter_map;
  STATIC_REQUIRE(filter_map_calls_once_per_element());
  STATIC_REQUIRE(filter_map(std::vector<int>{}, half_of_even).empty());
  STATIC_REQUIRE(filter_map(std::array{1, 3}, half_of_even).empty());
  STATIC_REQUIRE(filter_map(std::views::iota(0, 5), half_of_even) ==
                 std::vector{0, 1, 2});
  // A member that is an optional.
  STATIC_REQUIRE(
      filter_map(std::array{Reading{.value = 7}, Reading{.value = std::nullopt},
                            Reading{.value = 8}},
                 &Reading::value) == std::vector{7, 8});
  // Optionals themselves.
  STATIC_REQUIRE(filter_map(std::array{std::optional{3}, std::optional<int>{},
                                       std::optional{1}},
                            std::identity{}) == std::vector{3, 1});
}

TEST_CASE("gather picks the elements at the indices, in their order",
          "[core][algorithms][constexpr]") {
  using mov::core::gather;
  constexpr std::array values{10, 20, 30, 40};
  STATIC_REQUIRE(gather(values, std::array<std::size_t, 3>{3, 0, 3}) ==
                 std::vector{40, 10, 40});
  STATIC_REQUIRE(gather(values, std::vector<std::size_t>{}).empty());
  STATIC_REQUIRE(gather(std::vector{1, 2},
                        std::views::iota(std::size_t{0}, std::size_t{2})) ==
                 std::vector{1, 2});
}
