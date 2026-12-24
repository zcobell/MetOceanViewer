// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What every menu of the Details bar shares (mov/view/menu_rows.hpp): the
// groups each in one run, and the filter's word match.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <string_view>

#include "mov/view/menu_rows.hpp"
#include "mov/view/word_match.hpp"

namespace view = mov::view;

TEST_CASE("groups are contiguous when each is one run", "[view][menu]") {
  constexpr auto self = [](std::string_view s) { return s; };
  STATIC_REQUIRE(
      view::groups_contiguous(std::array<std::string_view, 0>{}, self));
  STATIC_REQUIRE(
      view::groups_contiguous(std::array<std::string_view, 1>{"a"}, self));
  STATIC_REQUIRE(view::groups_contiguous(
      std::array<std::string_view, 5>{"a", "a", "b", "c", "c"}, self));
  STATIC_REQUIRE(not view::groups_contiguous(
      std::array<std::string_view, 4>{"a", "b", "a", "c"}, self));
  STATIC_REQUIRE(not view::groups_contiguous(
      std::array<std::string_view, 5>{"a", "b", "b", "c", "b"}, self));
}

TEST_CASE("a filter matches every one of its words", "[view][menu]") {
  STATIC_REQUIRE(view::matches_words("temperature, water 00010", ""));
  STATIC_REQUIRE(view::matches_words("temperature, water 00010", "   "));
  STATIC_REQUIRE(view::matches_words("temperature, water 00010", "temp"));
  STATIC_REQUIRE(view::matches_words("temperature, water 00010", "water temp"));
  STATIC_REQUIRE(
      view::matches_words("temperature, water 00010", " 0001  wat "));
  STATIC_REQUIRE(
      not view::matches_words("temperature, water 00010", "air temp"));
  STATIC_REQUIRE(not view::matches_words("discharge", "discharges"));
}

TEST_CASE("a menu of rows with groups", "[view][menu]") {
  struct Row {
    std::string_view name;
    std::string_view group;
  };
  constexpr std::array rows{Row{.name = "a", .group = "G"},
                            Row{.name = "b", .group = "H"}};
  const view::Menu menu = view::menu_of(rows, &Row::name, view::no_detail,
                                        &Row::group, std::size_t{1});
  CHECK(menu.rows.size() == 2);
  CHECK(menu.rows[1] ==
        view::MenuRow{.label = "b", .detail = "", .group = "H"});
  CHECK(menu.chosen == std::size_t{1});
}
