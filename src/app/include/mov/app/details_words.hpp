// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the Details panel says when it has no data to show
// (docs/gui-design.md §4.7): plain sentences a user would say, naming the
// provider and, where it helps, what to do next. The technical account
// (the unit's window, the host, the reason: fetch::describe) is the
// Message's `details`, which the panel keeps behind a "Details" disclosure.

#include <QString>

#include "mov/app/message.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/fetch/error.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

/// A failed fetch from `provider` ("NOAA CO-OPS").
[[nodiscard]] Message failure_words(const fetch::Failure& failure,
                                    const QString& provider);
/// A fetch that made no progress for SelectionFetch::stall_timeout.
[[nodiscard]] Message stalled_words(const QString& provider);
/// A query the station cannot answer (never sent).
[[nodiscard]] Message not_offered_words(const core::QueryProblem& problem,
                                        const QString& provider);
/// A CO-OPS station whose menus are not known.
[[nodiscard]] Message unlisted_words(view::UnlistedReason reason);

}  // namespace mov::app
