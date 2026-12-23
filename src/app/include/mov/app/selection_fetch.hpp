// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <chrono>
#include <cstddef>
#include <memory>

#include "mov/app/clock.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

/// The fetch of the selected station's data (docs/gui-design.md §4.3).
///
/// - Selection::changed stops the current fetch at once (a result for the
///   previous station never arrives) and Query::requestEdited stops it
///   when the edited request differs from the one sent
///   (view::edited_request at the sent request's `now`, §4.2). Either
///   schedules one restart on a zero-delay timer, so a selection and a
///   query edit in one turn cost one fetch.
/// - restart() makes the request at the clock's `now` and starts it on its
///   StationFetch, which does the fetch: the outcomes that send nothing,
///   the one KeptChain, the USGS two stages, the stall timer, the
///   generation and the stale drops. A USGS site's series go to
///   Query::adopt (the StationFetch's sink), and the data request is the
///   query's after the adoption.
/// - cancel() stops the fetch in flight or the restart due this turn.
/// - The signals, generation(), loading() and stale_dropped() are the
///   StationFetch's.
///
/// Never destroyed from inside its own signals: they are its
/// StationFetch's, which enforces the rule (the qFatal names StationFetch).
///
/// GUI thread, the Network's: keep() checks it. Not registered for QML:
/// Details (G10c) shows the outcome and calls cancel() and retry().
class SelectionFetch : public QObject {
  Q_OBJECT

 public:
  /// Without progress for this long a fetch ends Stalled (S8).
  static constexpr std::chrono::seconds stall_timeout =
      StationFetch::stall_timeout;

  /// `selection`, `query`, the providers, `clock` and `timers` must
  /// outlive the object.
  SelectionFetch(const Selection& selection, Query& query,
                 FetchProviders providers, const Clock& clock,
                 TimerSource& timers, QObject* parent = nullptr);
  SelectionFetch(const SelectionFetch&) = delete;
  SelectionFetch& operator=(const SelectionFetch&) = delete;
  SelectionFetch(SelectionFetch&&) = delete;
  SelectionFetch& operator=(SelectionFetch&&) = delete;
  /// Cancels the fetch in flight.
  ~SelectionFetch() override = default;

  /// Stops the fetch in flight, or the restart due this turn, and ends it
  /// Cancelled; nothing when neither is there.
  void cancel();
  /// Fetches the current selection and query again, now.
  void retry();

  [[nodiscard]] FetchGeneration generation() const noexcept {
    return station_.generation();
  }
  /// Between started and the outcome.
  [[nodiscard]] bool loading() const noexcept { return station_.loading(); }
  /// Stage results dropped because their generation was not current.
  [[nodiscard]] std::size_t stale_dropped() const noexcept {
    return station_.stale_dropped();
  }

 Q_SIGNALS:
  /// A request was sent: loading, progress unknown.
  void started(mov::app::FetchGeneration generation);
  /// The fetch's progress (D82) in step `step`: units done of total, per
  /// step. Within a step it never decreases; the next step starts again
  /// from its own start.
  void progressed(mov::app::FetchGeneration generation,
                  mov::app::FetchStep step, mov::fetch::Progress progress);
  /// What the fetch ended in, with the generation of its started (Idle,
  /// InMemory, Unlisted and NotOffered have none, nor has a Cancelled restart
  /// that was due but not begun). Not emitted when a later change stops the
  /// fetch: the next restart's signals follow.
  void outcome(mov::app::FetchGeneration generation,
               const mov::app::FetchOutcome& outcome);
  /// A stage result of an older generation was dropped.
  void staleDropped();

 private:
  void on_selection_changed();
  void on_request_edited();
  /// Stops the fetch now and restarts it on the zero-delay timer.
  void schedule_restart();
  void restart();
  /// The sink of station_: adopts `series` into the query and returns the
  /// query's request at `now`.
  [[nodiscard]] view::EditedRequest adopt(
      const core::StationId<core::provider::Usgs>& station,
      core::usgs::SiteSeries series, core::Time now);

  Query* query_;
  const Clock* clock_;
  StationFetch station_;
  std::unique_ptr<Timer> restart_timer_;
};

}  // namespace mov::app
