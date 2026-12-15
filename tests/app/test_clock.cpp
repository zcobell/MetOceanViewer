// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "mov/app/app_services.hpp"
#include "mov/app/clock.hpp"
#include "mov/core/time.hpp"

using namespace std::chrono_literals;
using mov::app::MonotonicClock;

namespace {

// 2026-12-15T00:00:00Z
constexpr mov::core::Time start{std::chrono::sys_days{
    std::chrono::year{2026} / std::chrono::December / 15}};

}  // namespace

TEST_CASE("A MonotonicClock starts at the reading it is given",
          "[app][clock]") {
  const MonotonicClock clock{start};
  const mov::core::Time first = clock.now();
  const mov::core::Time second = clock.now();
  CHECK(first >= start);
  CHECK(second >= first);
  // Only the steady time since construction is added: far less than this.
  CHECK(second - start < 1h);
}

TEST_CASE("A MonotonicClock without a start reads the system clock once",
          "[app][clock]") {
  const auto before = std::chrono::time_point_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now());
  const MonotonicClock clock;
  const mov::core::Time reading = clock.now();
  CHECK(reading >= before);
  CHECK(reading - before < 1h);
}

TEST_CASE("AppServices hands out its clock and its timer source",
          "[app][services]") {
  mov::app::AppServices services;
  const auto before = std::chrono::time_point_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now());
  CHECK(services.clock().now() - before < 1h);
  const auto timer = services.timers().make_timer([] {});
  REQUIRE(timer != nullptr);
  CHECK_FALSE(timer->active());
}
