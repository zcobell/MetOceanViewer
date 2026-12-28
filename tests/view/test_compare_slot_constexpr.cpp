// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A compare member's slot (mov/view/compare_slot.hpp;
// docs/chart-design.md section 6.3).

#include <catch2/catch_test_macros.hpp>

#include "mov/test/must.hpp"
#include "mov/view/compare_slot.hpp"

using mov::test::must;
using mov::view::CompareSlot;

TEST_CASE("CompareSlot: six slots, lettered A to F", "[view][chart]") {
  STATIC_REQUIRE(must(CompareSlot::make(0)).letter() == 'A');
  STATIC_REQUIRE(must(CompareSlot::make(5)).letter() == 'F');
  STATIC_REQUIRE(must(CompareSlot::make(5)).index() == 5);
  STATIC_REQUIRE(not CompareSlot::make(6));
  STATIC_REQUIRE(must(CompareSlot::make(1)) < must(CompareSlot::make(2)));
}
