// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <optional>
#include <vector>

#include "mov/app/compare_set.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/session_parts.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/station.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/session.hpp"
#include "mov/view/type_states.hpp"

// A session as it is taken from the view-models. All that is done on the GUI
// thread shares the data; what copies them is completed()'s.

namespace mov::app {

/// What the user has made, at one moment.
struct WorkNow {
  view::SessionWork work;
  /// The stays of the compared stations. A member's choice is given when it
  /// joins. Later only a catalog or a site's series change it, never the user.
  std::array<std::optional<MemberId>, view::CompareSlot::count> stays;
};

/// The work in `parts`. `types` are the station types as they were opened or
/// remembered, with the tokens that this version does not know.
[[nodiscard]] WorkNow work_now(const SessionParts& parts,
                               const view::TypeStates& types);

/// Whether the user has made no change between the two. What a catalog changed
/// in a compared station that stayed is none.
[[nodiscard]] bool is_same_work(const WorkNow& before, const WorkNow& after);

/// `layer` with its data, which it shares.
[[nodiscard]] view::LayerState state_of(const ProjectLayer& layer);

/// Data that are shown, and what a session needs to know of their station.
struct ShownAnswer {
  FetchedArrival arrival;
  core::StationText name;
  core::Location location;
};

/// A session, all of one moment, with the answers still to be made of what is
/// shown.
struct CapturedSession {
  /// Without its answers.
  view::SessionState state;
  /// Of the selected station first, then of the compared ones and of the gauge
  /// beside a run. One can be there twice.
  std::vector<ShownAnswer> shown;
  /// The open session's own answers of those of these stations that show no
  /// data now: they are still on their way, or a newer request failed. Without
  /// them a save would lose data that the user has.
  std::vector<view::KeptAnswer> kept;
};

/// What belongs to a session and is in none of its parts: Sessions has it.
struct SessionExtras {
  /// As for work_now().
  view::TypeStates types;
  /// The window of the session that was opened, while the chart that it is for
  /// still waits for its data; then it is not the chart's yet.
  std::optional<core::TimeRange> window;
};

/// The session in `parts`. It shares all data, so it takes no time in their
/// size.
[[nodiscard]] CapturedSession capture_session(const SessionParts& parts,
                                              const SessionExtras& extras);

/// `captured` with its answers, which copies series: for the pool. An answer is
/// there once, and a kept one gives way to a shown one of the same question.
[[nodiscard]] view::SessionState completed(CapturedSession captured);

}  // namespace mov::app
