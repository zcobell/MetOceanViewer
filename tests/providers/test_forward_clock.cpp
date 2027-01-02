// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>

#include "mov/core/time.hpp"
#include "mov/providers/forward_clock.hpp"
#include "mov/test/providers/manual_clocks.hpp"

using namespace std::chrono_literals;
using mov::core::Time;
using mov::providers::ForwardClock;
using mov::test::providers::ManualClocks;

namespace {

constexpr Time noon{std::chrono::sys_days{std::chrono::year{2026} /
                                          std::chrono::December / 15} +
                    12h};

}  // namespace

TEST_CASE("A ForwardClock starts at its start and moves with the steady clock",
          "[providers][clock]") {
  ManualClocks clocks{noon};
  const ForwardClock wall{std::nullopt, clocks.sources()};
  const ForwardClock replay{noon - 24h * 400, clocks.sources()};
  CHECK(wall.now() == noon);
  CHECK(replay.now() == noon - 24h * 400);
  clocks.pass(90min);
  CHECK(wall.now() == noon + 90min);
  CHECK(replay.now() == noon - 24h * 400 + 90min);
}

TEST_CASE("A sleep that stops the steady clock moves a ForwardClock forward",
          "[providers][clock]") {
  ManualClocks clocks{noon};
  const ForwardClock clock{std::nullopt, clocks.sources()};
  const ForwardClock replay{noon - 24h * 400, clocks.sources()};
  clocks.pass(10min);
  clocks.suspend(8h);
  CHECK(clock.now() == noon + 8h + 10min);
  CHECK(replay.now() == noon - 24h * 400 + 8h + 10min);
  clocks.pass(1min);
  CHECK(clock.now() == noon + 8h + 11min);
  // And again, each sleep once.
  clocks.suspend(1h);
  CHECK(clock.now() == noon + 9h + 11min);
  CHECK(clock.now() == noon + 9h + 11min);
}

TEST_CASE("A ForwardClock follows the wall clock only past the tolerance",
          "[providers][clock]") {
  ManualClocks clocks{noon};
  const ForwardClock clock{std::nullopt, clocks.sources()};
  clocks.suspend(ForwardClock::tolerance);
  CHECK(clock.now() == noon);
  // Short sleeps add up, and are then made good whole.
  clocks.suspend(1ms);
  CHECK(clock.now() == noon + ForwardClock::tolerance + 1ms);
  clocks.suspend(ForwardClock::tolerance);
  CHECK(clock.now() == noon + ForwardClock::tolerance + 1ms);
}

TEST_CASE("A wall clock set back does not move a ForwardClock",
          "[providers][clock]") {
  ManualClocks clocks{noon};
  const ForwardClock clock{std::nullopt, clocks.sources()};
  clocks.set_wall(noon - 2h);
  CHECK(clock.now() == noon);
  clocks.pass(1min);
  CHECK(clock.now() == noon + 1min);
  // Ahead of where it was set to, a sleep is seen only past that.
  clocks.suspend(1h);
  CHECK(clock.now() == noon + 1min);
  clocks.suspend(3h);
  CHECK(clock.now() == noon + 2h + 1min);
}

TEST_CASE("A wall clock set ahead and back leaves a ForwardClock ahead",
          "[providers][clock]") {
  ManualClocks clocks{noon};
  const ForwardClock clock{std::nullopt, clocks.sources()};
  clocks.set_wall(noon + 3h);
  CHECK(clock.now() == noon + 3h);
  clocks.set_wall(noon);
  CHECK(clock.now() == noon + 3h);
  // It goes on; it does not wait for the wall clock.
  clocks.pass(1min);
  CHECK(clock.now() == noon + 3h + 1min);
  // A sleep longer than that puts it right.
  clocks.suspend(8h);
  CHECK(clock.now() == noon + 8h + 1min);
}

TEST_CASE("A clock set ahead and back between two readings is not noticed",
          "[providers][clock]") {
  ManualClocks clocks{noon};
  const ForwardClock clock{std::nullopt, clocks.sources()};
  clocks.set_wall(noon + 24h);
  clocks.set_wall(noon);
  CHECK(clock.now() == noon);
}
