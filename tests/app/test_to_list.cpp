// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// to_list and to_qstring: a range in a QList, UTF-8 text in a QString.

#include <QList>
#include <QString>
#include <QStringList>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <ranges>
#include <string_view>
#include <vector>

#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"

using mov::app::to_list;
using mov::app::to_qstring;

TEST_CASE("to_list keeps the elements in order", "[app][to_list]") {
  CHECK(to_list(std::array{3, 1, 2}) == QList<int>{3, 1, 2});
  CHECK(to_list(std::vector<int>{}).isEmpty());
  CHECK(to_list(std::views::iota(0, 6) | std::views::filter([](int i) {
                  return i % 2 == 0;
                })) == QList<int>{0, 2, 4});
}

TEST_CASE("to_list moves the elements of rvalues", "[app][to_list]") {
  const QList<std::shared_ptr<int>> made =
      to_list(std::views::iota(0, 2) | std::views::transform([](int i) {
                return std::make_shared<int>(i);
              }));
  REQUIRE(made.size() == 2);
  CHECK(made[1].use_count() == 1);
}

TEST_CASE("to_qstring reads UTF-8", "[app][to_list]") {
  constexpr std::array words{std::string_view{"Mátanzas"},
                             std::string_view{""}};
  const QStringList text = to_list(words | std::views::transform(to_qstring));
  CHECK(text == QStringList{QStringLiteral("Mátanzas"), QString{}});
}
