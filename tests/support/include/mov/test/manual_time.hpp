// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>

#include "mov/app/clock.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/time.hpp"

namespace mov::test {

/// ManualTime's clock and live timers, shared with the timers, which may
/// outlive it (manual_time.cpp).
struct ManualTimeState;

/// Time for tests of the app layer (docs/gui-design.md §4.11): a clock that
/// stands still and timers that fire only inside advance(), with no event
/// loop. Being both the Clock and the TimerSource of the code under test,
/// its readings and its timers agree. Linked as mov::test_manual_time.
class ManualTime final : public mov::app::TimerSource, public mov::app::Clock {
 public:
  explicit ManualTime(core::Time start);

  [[nodiscard]] std::unique_ptr<mov::app::Timer> make_timer(
      std::function<void()> on_fire) override;

  [[nodiscard]] core::Time now() const override;

  /// Moves the clock `by` forward (a negative `by` is zero), firing each
  /// timer that falls due on the way, in order of due time, then of start.
  /// During a callback now() is that timer's due time. A timer a callback
  /// starts fires in the same call if it falls due by the end.
  ///
  /// Time never goes back, even when a callback calls advance() itself:
  /// the inner call fires what falls due by its own end, and the outer call
  /// then ends at the later of the two ends.
  void advance(std::chrono::milliseconds by);

  /// Fires the one timer that is due first, if one is due now; false when none
  /// is. What an event loop does between two turns: advance() would also fire
  /// what that timer's callback starts for now.
  bool fire_one();

  /// The timers started and not yet fired, stopped or destroyed.
  [[nodiscard]] std::size_t active_timers() const;

 private:
  std::shared_ptr<ManualTimeState> state_;
};

}  // namespace mov::test
