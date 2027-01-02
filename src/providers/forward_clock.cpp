// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#include "mov/providers/forward_clock.hpp"

#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>

#include "mov/core/time.hpp"

namespace mov::providers {

ForwardClock::ForwardClock(std::optional<core::Time> start,
                           ClockSources sources)
    : sources_{std::move(sources)},
      steady_start_{sources_.steady()},
      wall_start_{sources_.wall()},
      start_{start.value_or(wall_start_)} {}

core::Time ForwardClock::now() const {
  // The steady clock first: a sleep between the two then shows at once.
  const auto steady = std::chrono::floor<std::chrono::milliseconds>(
      sources_.steady() - steady_start_);
  const std::int64_t seen = ((sources_.wall() - wall_start_) - steady).count();
  // Only ever raised, by the thread that has seen the most.
  std::int64_t ahead = ahead_.load();
  while (seen > ahead + tolerance.count()) {
    if (ahead_.compare_exchange_weak(ahead, seen)) {
      ahead = seen;
    }
  }
  return start_ + steady + std::chrono::milliseconds{ahead};
}

}  // namespace mov::providers
