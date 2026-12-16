// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "mov/app/app_services.hpp"

using namespace std::chrono_literals;

TEST_CASE("AppServices hands out its clock and its timer source",
          "[app][services]") {
  mov::app::AppServices services;
  const auto before = std::chrono::time_point_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now());
  CHECK(services.clock().now() - before < 1h);
  const auto timer = services.timer_source().make_timer([] {});
  REQUIRE(timer != nullptr);
  CHECK_FALSE(timer->active());
}
