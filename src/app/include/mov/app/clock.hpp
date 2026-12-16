// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <optional>

#include "mov/core/time.hpp"

namespace mov::app {

/// The application's reading of the time (docs/gui-design.md §4.11). Every
/// view-model that needs "now" takes a Clock, so a test sets the time and no
/// test depends on the wall clock.
class Clock {
 public:
  Clock() = default;
  Clock(const Clock&) = delete;
  Clock& operator=(const Clock&) = delete;
  Clock(Clock&&) = delete;
  Clock& operator=(Clock&&) = delete;
  virtual ~Clock() = default;

  [[nodiscard]] virtual core::Time now() const = 0;
};

/// Wall-clock time that only the steady clock moves, the Network's scheme
/// (providers::NetworkOptions::clock_start): `start`, or the system clock
/// read once when the clock is made, plus the steady time since. Readings
/// never go back, and a change of the computer's clock does not move them.
class SteadyWallClock final : public Clock {
 public:
  explicit SteadyWallClock(std::optional<core::Time> start = std::nullopt);

  [[nodiscard]] core::Time now() const override;

 private:
  std::chrono::steady_clock::time_point created_;
  core::Time base_;
};

}  // namespace mov::app
