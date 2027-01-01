// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <chrono>
#include <cstddef>
#include <cstdint>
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
#include "mov/view/saved_answer.hpp"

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
                 Cancelled, HeldBack, Restored>;

/// What a SelectionFetch follows, and where it looks before it asks.
struct SelectionFetchSources {
  const Selection& selection;
  Query& query;
  /// The open session's answers.
  SavedAnswers& saved;
};

/// Who is asked first.
enum class AskFirst : std::uint8_t {
  session,  ///< the open session's answers, and without one the network
  /// a Refresh or a Retry: newer data are wanted than the session has, or the
  /// providers' cache
  network,
};

/// How a fetch that asks `first` uses the providers' cache.
[[nodiscard]] constexpr providers::CacheUse cache_use(AskFirst first) {
  return first == AskFirst::network ? providers::CacheUse::renew
                                    : providers::CacheUse::read;
}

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
///   anything is sent, a restart takes a USGS site's series from the session,
///   which go to Query::adopt, and looks for the session's answer to the
///   query's question (view::question_of): with one it ends Restored. A site
///   whose series had to be fetched is looked up again once they, and so its
///   question, are known. While an answer is shown, an edit is compared with
///   its question and not with a request: a catalog that lands changes nothing
///   then, nor does the time.
/// - **ask_network()** asks the network, whatever the session or the providers'
///   cache has, and goes on doing so while the question stays the same: also
///   when the site's series come first, or a catalog lands before the request
///   can be made. Newer data are
///   told of (SavedAnswers::newer_came). Another question, a selection and
///   cancel() end that.
/// - **What a session file asks** is limited (SavedAnswers::budget_for) and can
///   end HeldBack, until the user selects the station, asks for its data
///   (ask_network(), "Fetch range") or for another range.
/// - **Asked again.** A fetch that asks the question which the data that came
///   last answer (a refresh, "Fetch range", a new catalog) says so
///   (asks_again): who shows those data keeps them until better ones come.
/// - cancel() stops the fetch in flight or the restart due this turn. With a
///   saved answer to the question it ends Restored: the user is where they were
///   before they asked for newer data. So does a fetch in vain of what was not
///   shown.
/// - The signals, generation(), loading() and stale_dropped() are the
///   StationFetch's.
///
/// Never destroyed from inside its own signals: they are its
/// StationFetch's, which enforces the rule (the qFatal names StationFetch).
///
/// GUI thread, the Network's: keep() checks it. Not registered for QML:
/// Details shows the outcome and calls cancel() and ask_network().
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
  /// Fetches the current selection and query again, now, from the network,
  /// whatever is shown, also in place of a saved answer: a Retry and a Refresh.
  /// A request is sent always, through the providers' gates as any other.
  void ask_network();

  /// Whether the fetch under way, or in an outcome the one that ended, asks the
  /// question that the data which came last for this selection answer.
  [[nodiscard]] bool asks_again() const { return shown_ and shown_ == asked_; }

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
  /// The user asked for the selected station's data, which a session file had
  /// asked for before.
  void lift_limit();
  void on_request_edited();
  void on_fetch_asked();
  /// Whether the query's range ends after `now`, when it was sent: its
  /// observations were still to come.
  [[nodiscard]] bool reached_past(core::Time now) const;
  /// Stops the fetch now and restarts it on the zero-delay timer.
  void schedule_restart();
  void restart();
  /// Has the query adopt the session's series of a USGS site that waits for
  /// them.
  void adopt_saved_series();
  /// Stops the fetch and ends Restored with the session's answer to the query's
  /// question; false, and nothing done, without one. Nothing may follow a true:
  /// a slot of the outcome may have started another fetch.
  [[nodiscard]] bool give_saved();
  void on_outcome(FetchGeneration generation, const FetchOutcome& result);
  /// The sink of station_: adopts `series` into the query and returns the
  /// query's request at `now`.
  [[nodiscard]] view::EditedRequest adopt(
      const core::StationId<core::provider::Usgs>& station,
      core::usgs::SiteSeries series, core::Time now);

  const Selection* selection_;
  Query* query_;
  SavedAnswers* saved_;
  const Clock* clock_;
  StationFetch station_;
  std::unique_ptr<Timer> restart_timer_;
  /// Of the next restart, and of the fetch under way.
  AskFirst first_ = AskFirst::session;
  /// What the last restart asked, with a USGS site's series once they are here;
  /// nullopt with nothing selected.
  std::optional<view::Question> asked_;
  /// What the data that came last answer; nullopt once another question was
  /// asked, or another station selected.
  std::optional<view::Question> shown_;
  /// The last fetch ended in data.
  bool fetched_ = false;
  /// The answer that the last one ended in, Restored; else null.
  SharedAnswer restored_;
};

}  // namespace mov::app
