// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <variant>

#include "mov/app/clock.hpp"
#include "mov/app/query.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

/// The open session has the answer: nothing was sent.
struct Restored {
  /// Never null.
  SharedAnswer answer;
  friend bool operator==(const Restored&, const Restored&) = default;
};

/// What a selection's fetch ends in: its StationFetch's outcomes, and Restored.
using SelectionOutcome =
    std::variant<Idle, InMemory, Unlisted, NotOffered, Fetched, Failed, Stalled,
                 Cancelled, Restored>;

/// What a SelectionFetch follows, and where it looks before it asks.
struct SelectionFetchSources {
  const Selection& selection;
  Query& query;
  /// The open session's answers.
  SavedAnswers& saved;
};

/// The fetch of the selected station's data (docs/gui-design.md §4.3).
///
/// - Selection::changed stops the current fetch at once (a result for the
///   previous station never arrives) and Query::requestEdited stops it
///   when the edited request differs from the one sent
///   (view::edited_request at the sent request's `now`, §4.2). Either
///   schedules one restart on a zero-delay timer, so a selection and a
///   query edit in one turn cost one fetch.
/// - Query::fetchAsked ("Fetch range") restarts it too when the last one
///   ended without data (failed, stalled, cancelled), though the request is
///   the one sent, and when its range reached past the time it was sent:
///   there may be new observations.
/// - restart() makes the request at the clock's `now` and starts it on its
///   StationFetch, which does the fetch: the outcomes that send nothing,
///   the one KeptChain, the USGS two stages, the stall timer, the
///   generation and the stale drops. A USGS site's series go to
///   Query::adopt (the StationFetch's sink), and the data request is the
///   query's after the adoption.
/// - **Saved answers** (SavedAnswers, docs/phase6-design.md §5). Before
/// anything
///   is sent, a restart looks for the session's answer to the query's question
///   (view::question_of), and with one ends Restored. It has the USGS site's
///   series too, which go to Query::adopt. A site whose series had to be
///   fetched is looked up again once its series, and so its question, are
///   known. While an answer is shown, an edit is compared with its question and
///   not with a request: a catalog that lands changes nothing then, nor does
///   the time.
/// - cancel() stops the fetch in flight or the restart due this turn. With a
///   saved answer to the question it ends Restored: the user is where they were
///   before they asked for newer data.
/// - The signals, generation(), loading() and stale_dropped() are the
///   StationFetch's.
///
/// Never destroyed from inside its own signals: they are its
/// StationFetch's, which enforces the rule (the qFatal names StationFetch).
///
/// GUI thread, the Network's: keep() checks it. Not registered for QML:
/// Details shows the outcome and calls cancel() and retry().
class SelectionFetch : public QObject {
  Q_OBJECT

 public:
  /// Without a sign of life for this long a fetch ends Stalled (S8).
  static constexpr std::chrono::seconds stall_timeout =
      StationFetch::stall_timeout;

  /// What `sources` name, the providers, `clock` and `timers` must outlive the
  /// object.
  SelectionFetch(SelectionFetchSources sources, FetchProviders providers,
                 const Clock& clock, TimerSource& timers,
                 QObject* parent = nullptr);
  SelectionFetch(const SelectionFetch&) = delete;
  SelectionFetch& operator=(const SelectionFetch&) = delete;
  SelectionFetch(SelectionFetch&&) = delete;
  SelectionFetch& operator=(SelectionFetch&&) = delete;
  /// Cancels the fetch in flight.
  ~SelectionFetch() override = default;

  /// Stops the fetch in flight, or the restart due this turn, and ends it
  /// Cancelled, or Restored; nothing when neither is there.
  void cancel();
  /// Fetches the current selection and query again, now, from the network: a
  /// saved answer to them is set aside.
  void retry();

  /// Whether a saved answer to the query's question was set aside, for
  /// show_saved().
  [[nodiscard]] bool has_saved() const;
  /// Ends Restored with that answer, now; nothing without one.
  void show_saved();

  [[nodiscard]] FetchGeneration generation() const noexcept {
    return station_.generation();
  }
  /// Between started and the outcome.
  [[nodiscard]] bool loading() const noexcept { return station_.loading(); }
  /// The request last made and when; nullopt before the first. At a Fetched
  /// outcome, the one it answers.
  [[nodiscard]] const std::optional<SentRequest>& sent() const noexcept {
    return station_.sent();
  }
  /// Stage results dropped because their generation was not current.
  [[nodiscard]] std::size_t stale_dropped() const noexcept {
    return station_.stale_dropped();
  }

 Q_SIGNALS:
  /// A request was sent: loading, progress unknown.
  void started(mov::app::FetchGeneration generation);
  /// The fetch's progress (D82) changed.
  void progressed(mov::app::FetchGeneration generation,
                  const mov::app::FetchProgress& progress);
  /// What the fetch ended in, with the generation of its started (Idle,
  /// InMemory, Unlisted, NotOffered and Restored have none, nor has a Cancelled
  /// restart that was due but not begun). Not emitted when a later change stops
  /// the fetch: the next restart's signals follow.
  void outcome(mov::app::FetchGeneration generation,
               const mov::app::SelectionOutcome& outcome);
  /// A stage result of an older generation was dropped.
  void staleDropped();

 private:
  void on_selection_changed();
  void on_request_edited();
  void on_fetch_asked();
  /// Whether the query's range ends after `now`, when it was sent: its
  /// observations were still to come.
  [[nodiscard]] bool reached_past(core::Time now) const;
  /// Stops the fetch now and restarts it on the zero-delay timer.
  void schedule_restart();
  void restart();
  /// The saved answer to the query's question, once the query has adopted the
  /// USGS site's series that came with it; null for none.
  [[nodiscard]] SharedAnswer saved_answer();
  /// Stops the fetch and ends Restored with saved_answer(); false, and nothing
  /// done, without one. Nothing may follow a true: a slot of the outcome may
  /// have started another fetch.
  [[nodiscard]] bool give_saved();
  /// The sink of station_: adopts `series` into the query and returns the
  /// query's request at `now`, or gives the saved answer to it.
  [[nodiscard]] view::EditedRequest adopt(
      const core::StationId<core::provider::Usgs>& station,
      core::usgs::SiteSeries series, core::Time now);

  Query* query_;
  SavedAnswers* saved_;
  const Clock* clock_;
  StationFetch station_;
  std::unique_ptr<Timer> restart_timer_;
  /// The last fetch ended in data.
  bool fetched_ = false;
  /// The answer that the last one ended in, Restored; else null.
  SharedAnswer restored_;
};

}  // namespace mov::app
