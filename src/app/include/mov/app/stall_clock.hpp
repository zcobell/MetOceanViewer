// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>

#include "mov/app/timer.hpp"
#include "mov/fetch/progress.hpp"

namespace mov::app {

/// Tells when a fetch has gone silent: the one rule for every fetch, a
/// station's (StationFetch) and a catalog refresh's (CatalogRefresher).
///
/// - It starts again at each sign of life (fetch::Progress::signs): the
///   fetch's own progress and, while it waits at the request gate, an answer
///   or a full 64 KiB of one from the host it waits for, to anyone. So six
///   buoys that share one place at a slow NDBC wait their turns, and a host
///   that says nothing is reported once `silence` has passed to everyone who
///   waits for it. Being let through is no sign.
/// - It stands still in a pause the server asked for (fetch::Activity::held),
///   and starts again when that is over.
/// - Otherwise it runs, and calls `on_stall` after `silence`.
class StallClock {
 public:
  StallClock(TimerSource& timers, std::chrono::milliseconds silence,
             std::function<void()> on_stall);

  /// A fetch, or its next step, begins.
  void start();
  /// The fetch reported `progress`, between start() and stop().
  void hear(const fetch::Progress& progress);
  /// The fetch is over.
  void stop();

 private:
  std::chrono::milliseconds silence_;
  std::unique_ptr<Timer> timer_;
  std::uint64_t signs_ = 0;
  bool held_ = false;
};

}  // namespace mov::app
