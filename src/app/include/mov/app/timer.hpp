// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>

#include "mov/app/clock.hpp"
#include "mov/core/time.hpp"

namespace mov::app {

namespace detail {
struct ManualTime;
}  // namespace detail

/// A single-shot timer made by a TimerSource. It calls its callback on the
/// thread that made it, from the event loop, once per start(). Destroying
/// it stops it. The callback may start, stop or destroy its own timer.
class Timer {
 public:
  Timer() = default;
  Timer(const Timer&) = delete;
  Timer& operator=(const Timer&) = delete;
  Timer(Timer&&) = delete;
  Timer& operator=(Timer&&) = delete;
  virtual ~Timer() = default;

  /// Fires once, `delay` from now (a negative delay is zero). Starting a
  /// running timer restarts it: only the new deadline fires.
  virtual void start(std::chrono::milliseconds delay) = 0;
  /// Does nothing if the timer is not running.
  virtual void stop() = 0;
  /// Started and not yet fired or stopped.
  [[nodiscard]] virtual bool active() const = 0;
};

/// Makes the timers of the view-models that wait (docs/gui-design.md
/// §4.11): a fetch's stall, a toast's expiry, the settings writer's
/// debounce, the camera's settle. The app's is QtTimerSource; tests use
/// ManualTimerSource, so no test depends on wall time.
class TimerSource {
 public:
  TimerSource() = default;
  TimerSource(const TimerSource&) = delete;
  TimerSource& operator=(const TimerSource&) = delete;
  TimerSource(TimerSource&&) = delete;
  TimerSource& operator=(TimerSource&&) = delete;
  virtual ~TimerSource() = default;

  /// A stopped timer that calls `fired` each time it fires. The timer may
  /// outlive the source.
  [[nodiscard]] virtual std::unique_ptr<Timer> make_timer(
      std::function<void()> fired) = 0;
};

/// Timers on QTimer: the event loop of the calling thread fires them.
class QtTimerSource final : public TimerSource {
 public:
  [[nodiscard]] std::unique_ptr<Timer> make_timer(
      std::function<void()> fired) override;
};

/// Time for tests: a clock that stands still and timers that fire only
/// inside advance(), with no event loop. Being both the Clock and the
/// TimerSource of the code under test, its readings and its timers agree.
class ManualTimerSource final : public TimerSource, public Clock {
 public:
  explicit ManualTimerSource(core::Time start);

  [[nodiscard]] std::unique_ptr<Timer> make_timer(
      std::function<void()> fired) override;

  [[nodiscard]] core::Time now() const override;

  /// Moves the clock `by` forward (a negative `by` is zero: time never goes
  /// back), firing each timer that falls due on the way, in order of due
  /// time, then of start. During a callback now() is that timer's due time.
  /// A timer a callback starts fires in the same call if it falls due by
  /// the end.
  void advance(std::chrono::milliseconds by);

  /// The timers started and not yet fired, stopped or destroyed.
  [[nodiscard]] std::size_t active_timers() const;

 private:
  // Shared with the timers, which may outlive the source.
  std::shared_ptr<detail::ManualTime> time_;
};

}  // namespace mov::app
