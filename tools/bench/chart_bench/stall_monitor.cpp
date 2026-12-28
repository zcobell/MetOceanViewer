// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "stall_monitor.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <string>
#include <thread>

#include "bench_core.hpp"

namespace mov::bench {

std::string stall_line(Checkpoint where, std::chrono::milliseconds limit) {
  return std::format(
      R"({{"tool":"chart_bench","format":{},"kind":"error","error":"stalled",)"
      R"("thread":"gui","scenario_index":{},"run":{},"frames":{},)"
      R"("no_progress_s":{}}})",
      json_format, where.scenario, where.run + 1, where.frames,
      std::chrono::duration_cast<std::chrono::seconds>(limit).count());
}

StallMonitor::StallMonitor(std::chrono::milliseconds limit)
    : limit_{limit},
      deadline_{(Clock::now() + limit).time_since_epoch().count()},
      thread_{[this] { watch(); }} {}

StallMonitor::~StallMonitor() {
  stop_.store(true, std::memory_order_relaxed);
  thread_.join();
}

void StallMonitor::progress(Checkpoint where) noexcept {
  scenario_.store(where.scenario, std::memory_order_relaxed);
  run_.store(where.run, std::memory_order_relaxed);
  frames_.store(where.frames, std::memory_order_relaxed);
  deadline_.store((Clock::now() + limit_).time_since_epoch().count(),
                  std::memory_order_relaxed);
}

void StallMonitor::watch() {
  using namespace std::chrono_literals;
  while (not stop_.load(std::memory_order_relaxed)) {
    std::this_thread::sleep_for(100ms);
    const Clock::time_point deadline{
        Clock::duration{deadline_.load(std::memory_order_relaxed)}};
    if (Clock::now() > deadline) {
      const std::string line =
          stall_line({.scenario = scenario_.load(std::memory_order_relaxed),
                      .run = run_.load(std::memory_order_relaxed),
                      .frames = frames_.load(std::memory_order_relaxed)},
                     limit_) +
          '\n';
      std::fputs(line.c_str(), stdout);
      std::fflush(stdout);
      std::fputs("chart_bench: the GUI thread made no progress; giving up\n",
                 stderr);
      std::_Exit(to_int(ExitCode::stalled));
    }
  }
}

}  // namespace mov::bench
