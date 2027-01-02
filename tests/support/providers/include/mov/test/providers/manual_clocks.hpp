// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <chrono>
#include <memory>

#include "mov/core/time.hpp"
#include "mov/providers/forward_clock.hpp"

namespace mov::test::providers {

/// The computer's two clocks as a test moves them.
class ManualClocks {
 public:
  explicit ManualClocks(core::Time wall)
      : state_{std::make_shared<State>(State{.wall = wall, .steady = {}})} {}

  /// Time passes, on both.
  void pass(std::chrono::milliseconds time) {
    state_->wall += time;
    state_->steady += time;
  }
  /// The computer sleeps, as Linux does: the steady clock stands still.
  void suspend(std::chrono::milliseconds time) { state_->wall += time; }
  /// Somebody sets the clock.
  void set_wall(core::Time wall) { state_->wall = wall; }

  /// They may outlive the ManualClocks.
  [[nodiscard]] mov::providers::ClockSources sources() const {
    return {.wall = [state = state_] { return state->wall; },
            .steady = [state = state_] { return state->steady; }};
  }

 private:
  struct State {
    core::Time wall;
    std::chrono::steady_clock::time_point steady;
  };
  std::shared_ptr<State> state_;
};

}  // namespace mov::test::providers
