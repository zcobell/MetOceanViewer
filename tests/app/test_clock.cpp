// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>

#include "mov/app/clock.hpp"
#include "mov/core/time.hpp"
#include "mov/test/providers/manual_clocks.hpp"

using namespace std::chrono_literals;
using mov::app::SteadyWallClock;

namespace {

// 2026-12-15T00:00:00Z
constexpr mov::core::Time start{std::chrono::sys_days{
    std::chrono::year{2026} / std::chrono::December / 15}};

}  // namespace

TEST_CASE("A SteadyWallClock starts at the reading it is given",
          "[app][clock]") {
  const SteadyWallClock clock{start};
  const mov::core::Time first = clock.now();
  const mov::core::Time second = clock.now();
  CHECK(first >= start);
  CHECK(second >= first);
  // Only the steady time since construction is added: far less than this.
  CHECK(second - start < 1h);
}

TEST_CASE("A SteadyWallClock without a start starts at the system clock",
          "[app][clock]") {
  const auto before = std::chrono::time_point_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now());
  const SteadyWallClock clock;
  const mov::core::Time reading = clock.now();
  CHECK(reading >= before);
  CHECK(reading - before < 1h);
}

TEST_CASE("After the computer slept a SteadyWallClock tells the time of day",
          "[app][clock]") {
  mov::test::providers::ManualClocks clocks{start};
  const SteadyWallClock clock{std::nullopt, clocks.sources()};
  clocks.suspend(8h);
  CHECK(clock.now() == start + 8h);
}
