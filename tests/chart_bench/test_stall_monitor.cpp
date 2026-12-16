// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>

#include "stall_monitor.hpp"

using mov::bench::Checkpoint;
using mov::bench::stall_line;
using mov::bench::StallMonitor;

TEST_CASE("stall_line says where the benchmark stalled",
          "[chart_bench][stall]") {
  using namespace std::chrono_literals;
  CHECK(stall_line({.scenario = 1, .run = 2, .frames = 40}, 90s) ==
        R"({"tool":"chart_bench","format":2,"kind":"error","error":"stalled",)"
        R"("thread":"gui","scenario_index":1,"run":3,"frames":40,)"
        R"("no_progress_s":90})");
}

TEST_CASE("StallMonitor stays quiet while there is progress",
          "[chart_bench][stall]") {
  // Destroyed at once: the watch thread stops and is joined, and a limit
  // this long never fires (firing would end the test process).
  using namespace std::chrono_literals;
  StallMonitor monitor{1h};
  monitor.progress({.scenario = 0, .run = 0, .frames = 1});
  monitor.progress({.scenario = 0, .run = 0, .frames = 2});
  SUCCEED("no stall");
}
