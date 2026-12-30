// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The unit a shift in time is told in (mov/view/time_amount.hpp) at compile
// time.

#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "mov/view/time_amount.hpp"

namespace {

using namespace std::chrono_literals;
using mov::view::amount_of;
using mov::view::TimeAmount;
using mov::view::TimeUnit;

}  // namespace

TEST_CASE("a time is told in the longest unit that divides it",
          "[view][time_amount]") {
  STATIC_REQUIRE(amount_of(30s) == TimeAmount{30.0, TimeUnit::second});
  STATIC_REQUIRE(amount_of(60s) == TimeAmount{1.0, TimeUnit::minute});
  STATIC_REQUIRE(amount_of(61s) == TimeAmount{61.0, TimeUnit::second});
  STATIC_REQUIRE(amount_of(90min) == TimeAmount{90.0, TimeUnit::minute});
  STATIC_REQUIRE(amount_of(1h) == TimeAmount{1.0, TimeUnit::hour});
  STATIC_REQUIRE(amount_of(36h) == TimeAmount{36.0, TimeUnit::hour});
  STATIC_REQUIRE(amount_of(48h) == TimeAmount{2.0, TimeUnit::day});
}

TEST_CASE("a time that is earlier has the same unit", "[view][time_amount]") {
  STATIC_REQUIRE(amount_of(-90min) == TimeAmount{-90.0, TimeUnit::minute});
  STATIC_REQUIRE(amount_of(-24h) == TimeAmount{-1.0, TimeUnit::day});
}

TEST_CASE("what is no whole number is told in seconds, no time in hours",
          "[view][time_amount]") {
  STATIC_REQUIRE(amount_of(0ms) == TimeAmount{0.0, TimeUnit::hour});
  STATIC_REQUIRE(amount_of(4500ms) == TimeAmount{4.5, TimeUnit::second});
  STATIC_REQUIRE(amount_of(-1ms) == TimeAmount{-0.001, TimeUnit::second});
  STATIC_REQUIRE(amount_of(1h + 1ms) == TimeAmount{3600.001, TimeUnit::second});
}
