// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>

namespace mov::bench {

/// The version of the report's lines (report.hpp's too).
inline constexpr int json_format = 3;

/// Where the benchmark was when it last made progress.
struct Checkpoint {
  std::uint32_t scenario;  ///< 0-based
  std::uint32_t run;       ///< 0-based within the scenario and parts
  std::uint32_t frames;    ///< frames seen in the current phase
};

/// The JSON line a stall prints: the error, where the benchmark was and how
/// long it had made no progress.
[[nodiscard]] std::string stall_line(Checkpoint where,
                                     std::chrono::milliseconds limit);

/// Ends the process when the GUI thread stops making progress, which the
/// GUI thread's own watchdog (a QTimer) cannot see: it runs on its own
/// thread, and when no progress() came for `limit` it prints stall_line()
/// on stdout and exits with ExitCode::stalled at once (std::_Exit: the GUI
/// thread is stuck, so nothing is cleaned up). Give it a longer limit than
/// the QTimer's, whose report has the partial statistics.
///
/// A std::thread with an atomic stop flag, not std::jthread: Apple's libc++
/// 18 and 19 (Xcode 16) declare jthread only with -fexperimental-library
/// (tests/core/test_toolchain_probe.cpp). The only blocking wait outside the
/// event loop in the benchmark is this thread's pause and its join (on
/// destruction, at most one pause): cmake/CheckBlockingCalls.cmake allows
/// this file.
class StallMonitor {
 public:
  explicit StallMonitor(std::chrono::milliseconds limit);
  StallMonitor(const StallMonitor&) = delete;
  StallMonitor& operator=(const StallMonitor&) = delete;
  StallMonitor(StallMonitor&&) = delete;
  StallMonitor& operator=(StallMonitor&&) = delete;
  ~StallMonitor();

  /// Called on progress (each frame): moves the deadline `limit` ahead.
  void progress(Checkpoint where) noexcept;

 private:
  using Clock = std::chrono::steady_clock;

  void watch();

  std::chrono::milliseconds limit_;
  std::atomic<Clock::rep> deadline_;
  std::atomic<std::uint32_t> scenario_{0};
  std::atomic<std::uint32_t> run_{0};
  std::atomic<std::uint32_t> frames_{0};
  std::atomic<bool> stop_{false};
  std::thread thread_;  // last: starts once the members above exist
};

}  // namespace mov::bench
