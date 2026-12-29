// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <string>
#include <utility>

#include "mov/core/shared.hpp"
#include "mov/test/must.hpp"

using mov::core::Shared;
using mov::test::must;

TEST_CASE("Shared is equal by value", "[core][shared]") {
  const Shared<std::string> a{"one"};
  Shared<std::string> same{"two"};
  CHECK_FALSE(a == same);
  same = a;
  CHECK(same.pointer() == a.pointer());
  CHECK(a == Shared<std::string>{"one"});
  CHECK(a->size() == 3);
}

TEST_CASE("Shared is never null", "[core][shared]") {
  CHECK_FALSE(Shared<std::string>::of(nullptr).has_value());
  // What a move leaves is the point, so it is not const.
  // NOLINTNEXTLINE(misc-const-correctness)
  Shared<std::string> a =
      must(Shared<std::string>::of(std::make_shared<const std::string>("one")));
  // NOLINTNEXTLINE(performance-move-const-arg): a move copies
  const Shared<std::string> b = std::move(a);
  CHECK(*b == "one");
  CHECK(*a == "one");  // NOLINT(bugprone-use-after-move): a move copies
}
