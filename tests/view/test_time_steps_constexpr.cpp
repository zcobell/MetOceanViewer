// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// step_between and detail::distance (mov/view/time_steps.hpp) at compile
// time: exact or saturated across the whole int64 range.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <limits>

#include "mov/core/time.hpp"
#include "mov/view/time_steps.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;

constexpr core::Time at(std::int64_t ms) {
  return core::Time{std::chrono::milliseconds{ms}};
}

constexpr std::int64_t lo = std::numeric_limits<std::int64_t>::min();
constexpr std::int64_t hi = std::numeric_limits<std::int64_t>::max();

}  // namespace

TEST_CASE("distance is exact and symmetric", "[view][time_steps]") {
  STATIC_REQUIRE(view::detail::distance(at(3), at(10)) == 7);
  STATIC_REQUIRE(view::detail::distance(at(10), at(3)) == 7);
  STATIC_REQUIRE(view::detail::distance(at(-4), at(4)) == 8);
  STATIC_REQUIRE(view::detail::distance(at(5), at(5)) == 0);
  // 2^64 - 1, beyond int64.
  STATIC_REQUIRE(view::detail::distance(at(lo), at(hi)) ==
                 std::numeric_limits<std::uint64_t>::max());
  STATIC_REQUIRE(view::detail::distance(at(0), at(lo)) == std::uint64_t{1}
                                                              << 63U);
}

TEST_CASE("step_between saturates", "[view][time_steps]") {
  STATIC_REQUIRE(view::step_between(at(3), at(10)) == 7ms);
  STATIC_REQUIRE(view::step_between(at(0), at(hi)) ==
                 core::Time::duration::max());
  STATIC_REQUIRE(view::step_between(at(lo), at(0)) ==
                 core::Time::duration::max());
  STATIC_REQUIRE(view::step_between(at(lo), at(hi)) ==
                 core::Time::duration::max());
  STATIC_REQUIRE(view::step_between(at(-1), at(hi - 1)) ==
                 core::Time::duration::max());
  STATIC_REQUIRE(view::step_between(at(0), at(hi - 1)) ==
                 core::Time::duration::max() - 1ms);
}
