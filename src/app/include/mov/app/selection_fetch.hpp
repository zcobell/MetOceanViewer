// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <variant>

#include "mov/app/clock.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/type_list.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

namespace detail {

template <class P>
using FetchedValueOf = fetch::Fetched<typename P::Value>;

}  // namespace detail

/// A provider's fetched series with the fetch's trail (warnings,
/// statistics): what a selection's fetch hands to Details. One alternative
/// per providers::DataProviders entry, in its order.
using RawSeries = core::apply_types<
    core::map_types<providers::DataProviders, detail::FetchedValueOf>,
    std::variant>;

// ---- What a selection's fetch ends in (docs/gui-design.md §4.3) ----

/// Nothing to fetch: nothing is selected.
struct Idle {
  friend constexpr bool operator==(Idle, Idle) = default;
};

/// A project station: nothing is fetched; its series are in memory, read
/// from its file (Details shows them from its layer).
struct InMemory {
  view::ProjectStationRef station;
  friend constexpr bool operator==(const InMemory&, const InMemory&) = default;
};

/// A CO-OPS station without menus (view::CoopsUnlisted says why): nothing
/// is asked until a catalog lists it with a product.
struct Unlisted {
  view::CoopsUnlisted station;
  friend bool operator==(const Unlisted&, const Unlisted&) = default;
};

/// The query makes no request (shown in Details, never sent).
struct NotOffered {
  core::QueryProblem problem;
  friend bool operator==(const NotOffered&, const NotOffered&) = default;
};

/// The fetched series, shared read-only: Details derives on the pool from
/// it and keeps it to derive again.
class Fetched {
 public:
  explicit Fetched(RawSeries raw)
      : raw_{std::make_shared<const RawSeries>(std::move(raw))} {}

  [[nodiscard]] const RawSeries& raw() const noexcept { return *raw_; }
  /// The same series, to hand to the pool (never null).
  [[nodiscard]] const std::shared_ptr<const RawSeries>& shared()
      const noexcept {
    return raw_;
  }

 private:
  std::shared_ptr<const RawSeries> raw_;
};

/// The fetch failed (fetch::Failure: the error and the unit, if one).
struct Failed {
  fetch::Failure failure;
  friend bool operator==(const Failed&, const Failed&) = default;
};

/// No progress for stall_timeout: the fetch was stopped.
struct Stalled {
  friend constexpr bool operator==(Stalled, Stalled) = default;
};

/// The user stopped the fetch (cancel()).
struct Cancelled {
  friend constexpr bool operator==(Cancelled, Cancelled) = default;
};

using FetchOutcome = std::variant<Idle, InMemory, Unlisted, NotOffered, Fetched,
                                  Failed, Stalled, Cancelled>;

/// Which fetch a signal belongs to: started, progressed and outcome of one
/// fetch carry the same generation. Each stop moves generation() on, so
/// after a Cancelled or Stalled outcome it is past the outcome's.
struct FetchGeneration {
  std::uint64_t value = 0;
  friend constexpr auto operator<=>(FetchGeneration, FetchGeneration) = default;
};

/// Which step of its fetch a progress belongs to: a USGS site whose series
/// are not adopted yet takes two (the series, then the data, 1 of 2 and 2
/// of 2); any other fetch one (1 of 1).
struct FetchStep {
  std::uint8_t number = 1;  ///< from 1
  std::uint8_t count = 1;
  friend constexpr bool operator==(FetchStep, FetchStep) = default;
};

/// The data providers a selection's fetch asks (AppServices' handles): one
/// reference per providers::DataProviders entry, in its order.
using FetchProviders = providers::DataProviderRefs;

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
/// - restart() makes the request: Idle, Unlisted or NotOffered are
///   outcomes at once; a request starts loading (started, progressed, then
///   one outcome). A USGS site whose series are not adopted yet fetches
///   them first, hands them to Query::adopt, then fetches the data of the
///   series chosen (or ends NotOffered when it has none).
/// - The fetch in flight is one KeptChain (§3.4 rule 2): one cancel stops
///   whichever stage runs. Its stages are plain continuations on this
///   object; nothing crosses a pool stage.
/// - cancel() stops the fetch in flight or the restart due this turn.
/// - The stall timer (stall_timeout, from the TimerSource) restarts at
///   every progress change and at the USGS stage switch; when it fires the
///   fetch stops and ends Stalled. No deadline is set in the fetch's
///   options: the Network's per-exchange limits still apply.
/// - A stage of an older generation drops its result and counts it
///   (stale_dropped, staleDropped). A cancelled chain never runs its
///   stage, so the count stays 0 unless that rule breaks.
///
/// GUI thread, the Network's: keep() checks it. Not registered for QML:
/// Details (G10c) shows the outcome and calls cancel() and retry().
class SelectionFetch : public QObject {
  Q_OBJECT

 public:
  /// Without progress for this long a fetch ends Stalled (S8).
  static constexpr std::chrono::seconds stall_timeout{120};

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
  ~SelectionFetch() override;

  /// Stops the fetch in flight, or the restart due this turn, and ends it
  /// Cancelled; nothing when neither is there.
  void cancel();
  /// Fetches the current selection and query again, now.
  void retry();

  [[nodiscard]] FetchGeneration generation() const noexcept {
    return generation_;
  }
  /// Between started and the outcome.
  [[nodiscard]] bool loading() const noexcept { return loading_; }
  /// Stage results dropped because their generation was not current.
  [[nodiscard]] std::size_t stale_dropped() const noexcept {
    return stale_dropped_;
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
  /// Unlisted and NotOffered have none, nor has a Cancelled restart that
  /// was due but not begun). Not emitted when a later change stops the
  /// fetch: the next restart's signals follow.
  void outcome(mov::app::FetchGeneration generation,
               const mov::app::FetchOutcome& outcome);
  /// A stage result of an older generation was dropped.
  void staleDropped();

 private:
  /// The request last made, and the `now` it was made at.
  struct Sent {
    view::EditedRequest request;
    core::Time now;
  };

  void on_selection_changed();
  void on_request_edited();
  void on_fetch_asked();
  /// Whether the query's range ends after `now`, when it was sent: its
  /// observations were still to come.
  [[nodiscard]] bool reached_past(core::Time now) const;
  /// Stops the fetch now and restarts it on the zero-delay timer.
  void schedule_restart();
  /// Cancels the chain and the stall timer and moves to a new generation.
  void stop();
  void restart();
  /// Starts what `request` (made at `now`) asks for, or ends in its
  /// outcome.
  void dispatch(view::EditedRequest request, core::Time now);
  /// A USGS site's series as the series stage hands them to Query::adopt:
  /// the id and the series as one value.
  struct FetchedSiteSeries {
    core::StationId<core::provider::Usgs> station;
    core::usgs::SiteSeries series;
  };

  void start_series(const core::StationId<core::provider::Usgs>& station);
  /// `step` is the data's step: 2 of 2 after the series, else 1 of 1.
  void on_series(std::expected<FetchedSiteSeries, fetch::Failure> fetched);
  void start_data(const core::ProviderRequest& request, FetchStep step);
  /// Arms the stall timer and, unless loading already, emits started.
  /// False when a slot of started() stopped the fetch.
  [[nodiscard]] bool begin_stage();
  template <class Value>
  void on_data(providers::Result<Value> result);
  /// Keeps `head`'s stage (step `step`), which hands the result to
  /// `on_result` while its generation is current.
  template <class T, class F>
  void keep_stage(providers::Head<T> head, FetchStep step, F on_result);
  void on_progress(FetchGeneration generation, FetchStep step,
                   fetch::Progress progress);
  void on_stall();
  /// Stops the fetch (or the restart due) and ends it with `result`.
  void stop_with(const FetchOutcome& result);
  void finish(FetchGeneration generation, const FetchOutcome& result);

  Query* query_;
  FetchProviders providers_;
  const Clock* clock_;
  /// The fetch in flight, whichever stage (§3.4 rule 2).
  providers::KeptChain pending_;
  FetchGeneration generation_;
  /// Counts keep_stage calls: a stage that ran inside keep() and started
  /// the next one has already replaced pending_.
  std::uint64_t stage_ = 0;
  bool loading_ = false;
  /// The last fetch ended in data.
  bool fetched_ = false;
  std::size_t stale_dropped_ = 0;
  std::optional<Sent> sent_;
  std::unique_ptr<Timer> restart_timer_;
  std::unique_ptr<Timer> stall_timer_;
};

}  // namespace mov::app
