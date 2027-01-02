// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>

#include "mov/core/time.hpp"
#include "mov/providers/forward_clock.hpp"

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

/// The application's clock: a providers::ForwardClock, as the Network's is, so
/// that the two agree after the computer has slept.
class SteadyWallClock final : public Clock {
 public:
  explicit SteadyWallClock(std::optional<core::Time> start = std::nullopt,
                           providers::ClockSources sources = {});

  [[nodiscard]] core::Time now() const override;

 private:
  providers::ForwardClock clock_;
};

}  // namespace mov::app
