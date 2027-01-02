// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <optional>

#include "mov/core/provider/coops.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

/// What is asked of the gauge beside a run's station.
struct PairQuestion {
  view::ObservedChoice choice;
  /// What an answer must have a value of, to be one: a gauge that measured
  /// nothing can send its prediction alone.
  view::SeriesOfGauge series;
  core::TimeRange range;
  /// Whether both ask the same of one gauge over one time. What nobody asks its
  /// network for, as a buoy's column, tells no two apart.
  friend bool operator==(const PairQuestion& a, const PairQuestion& b);
};

/// Whether both ask the same of the same gauge, whatever the time.
[[nodiscard]] bool same_series(const PairQuestion& a, const PairQuestion& b);

/// Whether the answer to `asked` is one to `question` too: of the same, over
/// all of its time.
[[nodiscard]] bool answers(const PairQuestion& asked,
                           const PairQuestion& question);

/// The server that `gauge` is asked of.
[[nodiscard]] fetch::Host host_of(const view::GaugeRef& gauge);

/// What to ask of the partner `paired` over `range`, the time that the run's
/// station covers. `picked` is observed_choice's. nullopt for a partner of a
/// file, which has all its data, and where the gauge does not have it.
[[nodiscard]] std::optional<PairQuestion> pair_question(
    const view::PairingInputs& inputs, const view::Paired& paired,
    const core::TimeRange& range,
    const std::optional<core::coops::Datum>& picked);

/// `asked` of its station over `range`.
[[nodiscard]] view::RequestState pair_request(const view::MemberChoice& asked,
                                              const core::TimeRange& range);

/// The requests that an answer to `question` takes at least, when nothing of it
/// is known: fetch::first_requests of its first choice, and the list of a USGS
/// site's series.
[[nodiscard]] std::size_t requests_of(const PairQuestion& question,
                                      core::Time now);

}  // namespace mov::app
