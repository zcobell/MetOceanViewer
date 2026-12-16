// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include "mov/app/clock.hpp"
#include "mov/app/timer.hpp"

namespace mov::app {

/// The services the view-models share (docs/gui-design.md §4.1), owned by
/// ui::CompositionRoot, which alone sees this object. AppState receives the
/// references it hands on (AppStateServices), never AppServices.
///
/// Adding a member: members are destroyed in reverse order of declaration,
/// so the declaration order is the teardown order of docs/gui-design.md
/// §3.4. A SerialQueue's own OnDestroy covers a plain drain or cancel; a
/// member that needs more (the settings writer: clear(), then the final
/// snapshot, then the join) takes those steps in an explicit destructor
/// body here, which runs before any member is destroyed.
class AppServices {
 public:
  AppServices() = default;

  [[nodiscard]] Clock& clock() noexcept { return clock_; }
  [[nodiscard]] TimerSource& timer_source() noexcept { return timer_source_; }

 private:
  SteadyWallClock clock_;
  QtTimerSource timer_source_;
};

}  // namespace mov::app
