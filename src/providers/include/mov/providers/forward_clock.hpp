// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>

#include "mov/core/time.hpp"

namespace mov::providers {

/// What a ForwardClock reads: the computer's own clocks, or a test's. Neither
/// is empty.
struct ClockSources {
  std::function<core::Time()> wall = [] {
    return std::chrono::floor<std::chrono::milliseconds>(
        std::chrono::system_clock::now());
  };
  std::function<std::chrono::steady_clock::time_point()> steady = [] {
    return std::chrono::steady_clock::now();
  };
};

/// The time of day, moved by the steady clock, whose readings never go back.
/// The Network and the application's clock are both one.
///
/// A steady clock can stand still while the computer sleeps: Linux's does
/// (CLOCK_MONOTONIC), those of macOS and Windows go on. So a reading also
/// looks at the wall clock, and when that has gone further than the steady one
/// by more than `tolerance`, the readings go forward by the difference.
///
/// A wall clock that is set ahead does the same: nothing here tells it from a
/// sleep. Set back again, it leaves the readings ahead, moving on with the
/// steady clock, until it has caught up with them or the program is started
/// again. One that is only set back changes nothing.
///
/// Any thread may read it, if the sources allow that (the computer's do).
class ForwardClock {
 public:
  /// Above what the two clocks drift apart between two readings, and far below
  /// what anybody sees in an age or the end of a range.
  static constexpr std::chrono::milliseconds tolerance{std::chrono::seconds{5}};

  /// The first reading is `start`, or the wall clock's.
  explicit ForwardClock(std::optional<core::Time> start = std::nullopt,
                        ClockSources sources = {});

  [[nodiscard]] core::Time now() const;

 private:
  ClockSources sources_;
  std::chrono::steady_clock::time_point steady_start_;
  core::Time wall_start_;
  core::Time start_;
  /// The milliseconds that the readings are ahead of the steady clock.
  mutable std::atomic<std::int64_t> ahead_{0};
};

}  // namespace mov::providers
