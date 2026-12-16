// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <functional>
#include <memory>

namespace mov::app {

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
/// §4.11). The application's is QtTimerSource; tests use
/// mov::test::ManualTime (tests/support), so no test depends on wall time.
class TimerSource {
 public:
  TimerSource() = default;
  TimerSource(const TimerSource&) = delete;
  TimerSource& operator=(const TimerSource&) = delete;
  TimerSource(TimerSource&&) = delete;
  TimerSource& operator=(TimerSource&&) = delete;
  virtual ~TimerSource() = default;

  /// A stopped timer that calls `on_fire` each time it fires. The timer may
  /// outlive the source.
  [[nodiscard]] virtual std::unique_ptr<Timer> make_timer(
      std::function<void()> on_fire) = 0;
};

/// Timers on QTimer: the event loop of the calling thread fires them.
class QtTimerSource final : public TimerSource {
 public:
  [[nodiscard]] std::unique_ptr<Timer> make_timer(
      std::function<void()> on_fire) override;
};

}  // namespace mov::app
