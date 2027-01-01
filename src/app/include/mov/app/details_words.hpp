// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the Details panel says when it has no data to show
// (docs/gui-design.md §4.7): plain sentences a user would say, naming the
// provider and, where it helps, what to do next. The technical account
// (the unit's window, the host, the reason: fetch::describe) is the
// Message's `details`, which the panel keeps behind a "Details" disclosure.

#include <QString>

#include "mov/app/data_state.hpp"
#include "mov/app/message.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/fetch/error.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

/// A failed fetch from `provider` ("NOAA CO-OPS") of a product whose
/// observations are `published` so: with none, that may be the reason.
[[nodiscard]] Message failure_words(const fetch::Failure& failure,
                                    const QString& provider,
                                    view::Published published);
/// Why data that a session file asks for were not loaded.
[[nodiscard]] Message held_back_words(const HeldBack& held);
/// What a fetch from `provider` ended in without data. A Cancelled one has the
/// words of a download that the user stopped.
[[nodiscard]] Message unanswered_words(const Unanswered& ended,
                                       const QString& provider,
                                       view::Published published);
/// Why observations published once_verified are missing, in one sentence.
[[nodiscard]] QString not_yet_verified_words();
/// A fetch under way: "Step 1 of 2 · 3 of 5 requests", or what it waits for in
/// place of the count; "Starting" before its requests are known.
[[nodiscard]] QString progress_words(const FetchProgress& progress);
/// "Not refreshed: Couldn't reach NOAA CO-OPS": the data from before are shown
/// still, for `why`.
[[nodiscard]] QString not_refreshed_words(const QString& why);
// Why a run's station has no gauge beside it, or not yet.

/// "Waiting for the station lists.": one that is still to come can have it.
[[nodiscard]] QString waiting_for_lists_words();
/// "Fetching Pensacola from NOAA CO-OPS.".
[[nodiscard]] QString fetching_gauge_words(const QString& gauge,
                                           const QString& provider);
/// "Pensacola has no data for the run's time.".
[[nodiscard]] QString gauge_without_words(const QString& gauge);
/// "Pensacola: Couldn't reach NOAA CO-OPS.", of `why` as a message says it.
[[nodiscard]] QString gauge_failed_words(const QString& gauge,
                                         const QString& why);
/// "The data of Pensacola are of another time.": the run's chart has none.
[[nodiscard]] QString gauge_of_another_time_words(const QString& gauge);
/// "The data of Pensacola could not be shown.": the memory ran out.
[[nodiscard]] QString gauge_not_drawn_words(const QString& gauge);
/// Why the station that the user chose is not there.
[[nodiscard]] QString pair_gone_words(view::WhyGone why);

/// Why a project station's data are not asked for: "The data come from a file".
[[nodiscard]] QString data_from_a_file();
/// Why data can't be refreshed now: they are being fetched already.
[[nodiscard]] QString data_on_their_way();
/// A fetch without a sign of life for SelectionFetch::stall_timeout.
[[nodiscard]] Message stalled_words(const QString& provider);
/// A query the station cannot answer (never sent).
[[nodiscard]] Message not_offered_words(const core::QueryProblem& problem,
                                        const QString& provider);
/// A CO-OPS station whose menus are not known.
[[nodiscard]] Message unlisted_words(view::UnlistedReason reason);
/// What a station no longer offers, as its menu named it.
[[nodiscard]] QString gone_label(const view::NoLongerOffered& gone);

}  // namespace mov::app
