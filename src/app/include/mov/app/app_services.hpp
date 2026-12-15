// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include "mov/app/clock.hpp"
#include "mov/app/timer.hpp"

namespace mov::app {

/// The services the view-models share (docs/gui-design.md §4.1): made once
/// by ui::run_application, which alone sees this object, and destroyed
/// after AppState. AppState hands each view-model references to just the
/// services it uses, never to AppServices.
///
/// Members are destroyed in reverse order of declaration, and that order is
/// the teardown of §3.4: the Network goes first (it shuts its jobs down
/// before its transport), the serial queues last.
class AppServices {
 public:
  AppServices() = default;

  [[nodiscard]] Clock& clock() noexcept { return clock_; }
  [[nodiscard]] TimerSource& timers() noexcept { return timers_; }

 private:
  MonotonicClock clock_;
  QtTimerSource timers_;
};

}  // namespace mov::app
