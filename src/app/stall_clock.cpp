// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/stall_clock.hpp"

#include <chrono>
#include <functional>
#include <utility>

#include "mov/app/timer.hpp"
#include "mov/fetch/progress.hpp"

namespace mov::app {

StallClock::StallClock(TimerSource& timers, std::chrono::milliseconds silence,
                       std::function<void()> on_stall)
    : silence_{silence}, timer_{timers.make_timer(std::move(on_stall))} {}

void StallClock::start() {
  signs_ = 0;
  held_ = false;
  timer_->start(silence_);
}

void StallClock::hear(const fetch::Progress& progress) {
  const bool sign = std::exchange(signs_, progress.signs) != progress.signs;
  const bool held = progress.activity == fetch::Activity::held;
  const bool was_held = std::exchange(held_, held);
  if (held) {
    timer_->stop();
  } else if (sign or was_held) {
    timer_->start(silence_);
  }
}

void StallClock::stop() { timer_->stop(); }

}  // namespace mov::app
