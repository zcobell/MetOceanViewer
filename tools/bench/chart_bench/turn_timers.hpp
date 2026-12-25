// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

#include "mov/app/timer.hpp"

namespace mov::bench {

/// When the chart's turns since the last frame ran: from the first one's start
/// to the last one's end.
struct Turns {
  std::chrono::steady_clock::time_point began;
  std::chrono::steady_clock::time_point ended;
};

/// `timers`, noting in `turns` when their callbacks run. Both must outlive
/// this object and its timers.
class TurnTimers final : public app::TimerSource {
 public:
  TurnTimers(app::TimerSource& timers, std::optional<Turns>& turns)
      : timers_{&timers}, turns_{&turns} {}

  [[nodiscard]] std::unique_ptr<app::Timer> make_timer(
      std::function<void()> on_fire) override {
    return timers_->make_timer([turns = turns_, on_fire = std::move(on_fire)] {
      const auto began = std::chrono::steady_clock::now();
      on_fire();
      *turns = Turns{.began = *turns ? (*turns)->began : began,
                     .ended = std::chrono::steady_clock::now()};
    });
  }

 private:
  app::TimerSource* timers_;
  std::optional<Turns>* turns_;
};

}  // namespace mov::bench
