// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// When a fetch counts as silent (mov/app/stall_clock.hpp). What a fetch
// reports is test_progress.cpp's, a station's fetch and the refresh over it
// test_station_fetch.cpp's and test_catalog_refresher.cpp's ([stall]).

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>

#include "mov/app/stall_clock.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/progress.hpp"
#include "mov/test/manual_time.hpp"

namespace {

using mov::app::StallClock;
using mov::fetch::Activity;
using mov::fetch::Progress;
using namespace std::chrono_literals;

struct Rig {
  void hear(Activity activity, std::uint64_t signs) {
    clock.hear(Progress{.units = {}, .activity = activity, .signs = signs});
  }

  mov::test::ManualTime time{mov::core::Time{}};
  int stalls = 0;
  StallClock clock{time, 120s, [this] { ++stalls; }};
};

}  // namespace

TEST_CASE("a clock nobody hears from runs out once", "[app][stall]") {
  Rig rig;
  rig.time.advance(10min);
  CHECK(rig.stalls == 0);  // not started
  rig.clock.start();
  rig.time.advance(120s - 1ms);
  CHECK(rig.stalls == 0);
  rig.time.advance(1ms);
  CHECK(rig.stalls == 1);
  rig.time.advance(10min);
  CHECK(rig.stalls == 1);
}

TEST_CASE("a sign of life starts the clock again, and nothing else does",
          "[app][stall]") {
  Rig rig;
  rig.clock.start();
  rig.time.advance(100s);
  SECTION("a sign, waiting or not") {
    rig.hear(Activity::waiting, 1);
    rig.time.advance(100s);
    rig.hear(Activity::active, 2);
    rig.time.advance(120s - 1ms);
    CHECK(rig.stalls == 0);
    rig.time.advance(1ms);
  }
  SECTION("another activity without one: let through, or waiting again") {
    rig.hear(Activity::waiting, 0);
    rig.time.advance(10s);
    rig.hear(Activity::active, 0);
    rig.time.advance(10s - 1ms);
    CHECK(rig.stalls == 0);
    rig.time.advance(1ms);
  }
  CHECK(rig.stalls == 1);
}

TEST_CASE("the clock stands still in a pause the server asked for",
          "[app][stall]") {
  Rig rig;
  rig.clock.start();
  rig.time.advance(100s);
  rig.hear(Activity::held, 1);
  rig.time.advance(1h);
  rig.hear(Activity::held, 2);  // a sign in the pause does not start it
  rig.time.advance(1h);
  CHECK(rig.stalls == 0);
  rig.hear(Activity::waiting, 2);
  rig.time.advance(120s - 1ms);
  CHECK(rig.stalls == 0);
  rig.time.advance(1ms);
  CHECK(rig.stalls == 1);
}

TEST_CASE("a stopped clock is silent, and starts whole", "[app][stall]") {
  Rig rig;
  rig.clock.start();
  rig.hear(Activity::held, 7);
  rig.clock.stop();
  rig.time.advance(1h);
  CHECK(rig.stalls == 0);
  // Another fetch counts its signs from none, and is not held.
  rig.clock.start();
  rig.hear(Activity::active, 0);
  rig.time.advance(120s);
  CHECK(rig.stalls == 1);
}
