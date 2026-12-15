// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/clock.hpp"

#include <chrono>
#include <optional>

#include "mov/core/time.hpp"

namespace mov::app {

MonotonicClock::MonotonicClock(std::optional<core::Time> start)
    : created_{std::chrono::steady_clock::now()},
      base_{start.value_or(
          std::chrono::time_point_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now()))} {}

core::Time MonotonicClock::now() const {
  return base_ + std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now() - created_);
}

}  // namespace mov::app
