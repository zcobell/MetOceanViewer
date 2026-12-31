// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <optional>
#include <vector>

#include "mov/app/compare_set.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/saved_answers.hpp"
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

/// Data that are shown, and what a session needs to know of their station.
struct ShownAnswer {
  FetchedArrival arrival;
  core::StationText name;
  core::Location location;
};

struct CapturedSession {
  /// Without its answers.
  view::SessionState state;
  /// Of the selected station first, then of the compared ones and of the gauge
  /// beside a run. One can be there twice.
  std::vector<ShownAnswer> shown;
  /// The open session's own answers while what is shown of them is still on its
  /// way: without them a save right after an open would lose data. Else empty.
  std::vector<SharedAnswer> coming;
};

/// The session in `parts`, whose work now is `work`. It shares all data, so it
/// takes no time in their size.
[[nodiscard]] CapturedSession capture_session(const SessionParts& parts,
                                              view::SessionWork work);

/// `captured` with its answers, which copies series: for the pool.
[[nodiscard]] view::SessionState completed(CapturedSession captured);

}  // namespace mov::app
