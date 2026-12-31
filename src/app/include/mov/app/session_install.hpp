// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <expected>
#include <vector>

#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/session_parts.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/io/error.hpp"
#include "mov/view/session.hpp"

namespace mov::app {

/// A session with everything made that takes time in the size of its data, so
/// that install_session() takes none. The default one is a new session.
struct PreparedSession {
  PreparedLayers layers{};
  view::SessionWork work{};
  view::SessionLook look{};
  std::vector<SharedAnswer> answers{};
};

/// `state` with its layers built: for the pool. `stop` is polled between two
/// layers. Throws what building one throws (out of memory), so call it guarded.
[[nodiscard]] std::expected<PreparedSession, io::Cancelled> prepare_session(
    view::SessionState state, const core::StopToken& stop);

/// Puts `next` in place of the session in `parts`, in one turn of the event
/// loop. The parts are changed one after the other, and each tells of it, so
/// their listeners see states in between. Every one of these can be shown: at
/// first nothing is selected, compared or plotted, then the layers, the
/// networks' types, the pairs and the answers are replaced, and only then is
/// something shown of them again. Nothing is asked of a network for a station
/// whose answer the session has.
void install_session(const SessionParts& parts, PreparedSession next);

}  // namespace mov::app
