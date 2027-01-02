// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <type_traits>
#include <variant>

#include "mov/app/clock.hpp"
#include "mov/app/request_budget.hpp"
#include "mov/app/stall_clock.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/type_list.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/fetch/progress.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace detail {

template <class P>
using FetchedValueOf = fetch::Fetched<typename P::Value>;

}  // namespace detail

/// A provider's fetched series with the fetch's trail (warnings,
/// statistics): what a station's fetch hands to Details. One alternative
/// per providers::DataProviders entry, in its order.
using RawSeries = core::apply_types<
    core::map_types<providers::DataProviders, detail::FetchedValueOf>,
    std::variant>;

// ---- What a station's fetch ends in (docs/gui-design.md §4.3) ----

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

/// The query makes no request (the reason is shown, nothing is sent).
struct NotOffered {
  core::QueryProblem problem;
  friend bool operator==(const NotOffered&, const NotOffered&) = default;
};

/// The fetched series, shared read-only: Details derives on the pool from
/// it and keeps it to derive again.
class Fetched {
 public:
  Fetched(RawSeries raw, core::Time arrived)
      : raw_{std::make_shared<const RawSeries>(std::move(raw))},
        arrived_{arrived} {}

  [[nodiscard]] const RawSeries& raw() const noexcept { return *raw_; }
  /// The same series, to hand to the pool (never null).
  [[nodiscard]] const std::shared_ptr<const RawSeries>& shared()
      const noexcept {
    return raw_;
  }
  /// When they came from the network: before the fetch began, of data that the
  /// providers had kept.
  [[nodiscard]] core::Time arrived() const noexcept { return arrived_; }

 private:
  std::shared_ptr<const RawSeries> raw_;
  core::Time arrived_;
};

/// The fetch failed (fetch::Failure: the error and the unit, if one).
struct Failed {
  fetch::Failure failure;
  friend bool operator==(const Failed&, const Failed&) = default;
};

/// No sign of life for stall_timeout (StallClock): the fetch was stopped.
struct Stalled {
  friend constexpr bool operator==(Stalled, Stalled) = default;
};

/// The user stopped the fetch (cancel()).
struct Cancelled {
  friend constexpr bool operator==(Cancelled, Cancelled) = default;
};

/// Nothing was sent: a session file asks for it and not the user, and it takes
/// more requests than its RequestBudget has left.
struct HeldBack {
  /// What the fetch starts with.
  std::size_t requests;
  friend constexpr bool operator==(const HeldBack&, const HeldBack&) = default;
};

using FetchOutcome = std::variant<Idle, InMemory, Unlisted, NotOffered, Fetched,
                                  Failed, Stalled, Cancelled, HeldBack>;

/// Whether a state offers Retry: it ended without data, for whatever reason.
/// One rule for Details and the compared stations. A station that answered that
/// it has no data (fetch::NoData) offers it too: they may have come since.
template <class... States>
[[nodiscard]] constexpr bool can_retry(const std::variant<States...>& state) {
  static_assert((std::is_same_v<States, Failed> or ...) and
                (std::is_same_v<States, Stalled> or ...) and
                (std::is_same_v<States, Cancelled> or ...) and
                (std::is_same_v<States, HeldBack> or ...));
  return std::holds_alternative<Failed>(state) or
         std::holds_alternative<Stalled>(state) or
         std::holds_alternative<Cancelled>(state) or
         std::holds_alternative<HeldBack>(state);
}

/// Which fetch a signal belongs to: started, progressed and outcome of one
/// fetch carry the same generation. Each stop moves generation() on, so
/// after a Cancelled or Stalled outcome it is past the outcome's.
///
/// A generation is one fetch object's: two objects count from the same
/// start, so their generations do not tell their fetches apart.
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

/// What a fetch has been waiting for since StationFetch::wait_told_after:
/// something to tell, unlike the short waits between a fetch's own requests
/// (fetch::HostPolicy::min_spacing).
enum class FetchWait : std::uint8_t {
  none,
  others,  ///< its turn, behind other requests to the same service
  server,  ///< the end of a pause the service asked for
};

/// How far a fetch is.
struct FetchProgress {
  FetchStep step;
  /// The step's requests done of known; nullopt until it has planned them.
  /// Within a step they never decrease.
  std::optional<fetch::Units> units;
  FetchWait wait = FetchWait::none;
  friend constexpr bool operator==(const FetchProgress&,
                                   const FetchProgress&) = default;
};

/// The data providers a station's fetch asks (AppServices' handles): one
/// reference per providers::DataProviders entry, in its order.
using FetchProviders = providers::DataProviderRefs;

/// A request a fetch made, and the `now` it was made at: a Latest range
/// resolves at its `now`, so an owner deciding whether an edit needs a new
/// fetch makes the request again at this `now` and compares
/// (view::edited_request).
struct SentRequest {
  view::EditedRequest request;
  core::Time now;
  friend bool operator==(const SentRequest&, const SentRequest&) = default;
};

/// Where a USGS site's series go when the series stage has them: the
/// owner adopts them into the station's choice (SelectionFetch: Query::
/// adopt) and returns the data request of the series chosen, made at
/// `now` (the clock's when the stage ran, read once by StationFetch, so
/// sent().now is the instant the request was resolved at). It runs
/// synchronously in the stage, so nothing can come between the adoption
/// and the data request.
///
/// Contract: it adopts, so it never returns a SeriesFirst (if it does, the
/// fetch ends Idle with a warning naming the site; asking again would
/// loop), and it does not throw (an exception would be stored in a future
/// nobody reads, and the fetch would end Stalled). It may stop, cancel or
/// start the fetch; that ends the stage.
using AdoptSeries = std::function<view::EditedRequest(
    const core::StationId<core::provider::Usgs>& station,
    core::usgs::SiteSeries series, core::Time now)>;

/// The fetch of one station's data (docs/gui-design.md §4.3,
/// docs/chart-design.md §6.3): one request at a time, given whole to
/// start(). It knows no Selection and no Query: SelectionFetch drives one
/// for the selected station, and the compare set one per member.
///
/// - start(request, now, cache) stops the fetch in flight and makes `request`:
///   NothingToFetch ends Idle at once, an InMemory InMemory, a
///   CoopsUnlisted Unlisted, a QueryProblem NotOffered; a ProviderRequest
///   starts loading (started, progressed, then one outcome). A SeriesFirst
///   fetches the site's series, hands them to the AdoptSeries sink, then
///   fetches the data of the request the sink returns (or ends in its outcome,
///   NotOffered when the site has no series to ask).
/// - A request that a session file asks for comes with a RequestBudget: what
///   takes more than it has left ends HeldBack, and nothing is sent.
/// - The fetch in flight is one KeptChain (§3.4 rule 2): one cancel stops
///   whichever stage runs. Its stages are plain continuations on this
///   object; nothing crosses a pool stage.
/// - stop() stops the fetch in flight without an outcome and moves to a
///   new generation; cancel() stops the fetch in flight and ends it
///   Cancelled, and does nothing when nothing is loading.
/// - **One outcome per generation**, and generations grow in the order of
///   their started signals. Signals are synchronous, so a slot that calls
///   start() from inside an emission makes the next generation's signals
///   reach the later slots first: a listener among several drops a signal
///   whose generation is below the last one it saw.
/// - A fetch with no sign of life for stall_timeout is stopped and ends
///   Stalled (StallClock). The clock starts anew with the second step of a
///   USGS site. No deadline is set in the fetch's options.
/// - progressed comes only when there is something new to tell: a request
///   done, or a wait for others that has lasted wait_told_after.
/// - A stage of an older generation drops its result and counts it
///   (stale_dropped, staleDropped). A cancelled chain never runs its stage. But
///   the head can have finished already at keep(): a job that ends in its first
///   steps, such as a plan of no units, or a cache hit whose copy the pool
///   finished first. Its stage then runs inside keep(), before pending_ holds
///   the chain, and a stop made from the progress told there drops that stage's
///   result as stale.
///
/// **Never destroyed from inside its own signals or its sink**: a stage
/// goes on using the object after it emits or calls the sink. To drop a
/// fetch from there (a compare member removed from its outcome slot),
/// stop() it at once and deleteLater() it: the deferred delete runs on a
/// later turn of the event loop, after the stage has returned. The
/// destructor checks the rule (qFatal); notifying() tells whether a
/// signal or the sink of this object is running. A fetch waiting for its
/// deferred delete still holds its sink, which captures its owner: make it
/// a QObject child of that owner, or never start it again.
///
/// GUI thread, the Network's: keep() checks it, and start(), stop() and
/// cancel() assert it.
class StationFetch : public QObject {
  Q_OBJECT

 public:
  /// Without progress for this long a fetch ends Stalled (S8).
  static constexpr std::chrono::seconds stall_timeout{120};
  /// How long a fetch waits for others before it says so. PROVISIONAL.
  static constexpr std::chrono::seconds wait_told_after{1};

  /// The providers and `clock` must outlive the object (a timer may
  /// outlive its source). `adopt` is not empty (qFatal otherwise).
  /// `priority` is its requests' at the gate.
  StationFetch(FetchProviders providers, fetch::Priority priority,
               AdoptSeries adopt, const Clock& clock, TimerSource& timers,
               QObject* parent = nullptr);
  StationFetch(const StationFetch&) = delete;
  StationFetch& operator=(const StationFetch&) = delete;
  StationFetch(StationFetch&&) = delete;
  StationFetch& operator=(StationFetch&&) = delete;
  /// Cancels the fetch in flight. Inside one of the object's own signals or
  /// its sink it ends the process (qFatal): see the class comment.
  ~StationFetch() override;

  /// Stops the fetch in flight and makes `request`, made at `now`, which
  /// becomes sent(). `cache` is how each of its steps uses the providers'
  /// cache. With a `budget`, which must outlive the fetch, each step is sent
  /// only when that has its requests left; else the fetch ends HeldBack.
  /// `latest` is the span, when the request's range is the latest at `now`
  /// (providers::FetchOptions::latest).
  void start(view::EditedRequest request, core::Time now,
             providers::CacheUse cache = providers::CacheUse::read,
             RequestBudget* budget = nullptr,
             std::optional<core::Latest> latest = std::nullopt);
  /// Stops the fetch in flight, if one is, without an outcome, and moves
  /// to a new generation.
  void stop();
  /// Stops the fetch in flight and ends it Cancelled with the generation it
  /// had; generation() then moves on. Nothing when nothing is loading: the
  /// last generation has had its outcome (SelectionFetch ends a restart
  /// due Cancelled itself).
  void cancel();

  [[nodiscard]] FetchGeneration generation() const noexcept {
    return generation_;
  }
  /// Between started and the outcome.
  [[nodiscard]] bool loading() const noexcept { return loading_; }
  /// Stage results dropped because their generation was not current: 0
  /// unless a stop was made from the progress told inside keep() (see the
  /// class comment).
  [[nodiscard]] std::size_t stale_dropped() const noexcept {
    return stale_dropped_;
  }
  /// How far it is, as last told; before the first progressed, the step alone.
  [[nodiscard]] const FetchProgress& progress() const noexcept { return told_; }
  /// The request last made, by start() or by the sink after the USGS
  /// series; nullopt before the first start().
  [[nodiscard]] const std::optional<SentRequest>& sent() const noexcept {
    return sent_;
  }
  /// Whether one of this object's signals, or its sink, is running: the
  /// object must not be destroyed now.
  [[nodiscard]] bool notifying() const noexcept { return notifying_ > 0; }

 Q_SIGNALS:
  /// A request was sent: loading, progress unknown.
  void started(mov::app::FetchGeneration generation);
  /// The fetch's progress (D82) changed.
  void progressed(mov::app::FetchGeneration generation,
                  const mov::app::FetchProgress& progress);
  /// What the fetch ended in, once per generation, with the generation of
  /// its started. Idle, InMemory, Unlisted, NotOffered and HeldBack made by
  /// start() have no started; after a USGS series stage, the sink's request can
  /// end NotOffered, Idle or InMemory with the series' started. Not emitted
  /// when stop() or start() stops the fetch. It can be emitted inside
  /// another of the object's emissions (class comment), and inside start()
  /// also for a request that was sent (a cache hit): an owner registers the
  /// fetch before it starts it.
  void outcome(mov::app::FetchGeneration generation,
               const mov::app::FetchOutcome& outcome);
  /// A stage result of an older generation was dropped.
  void staleDropped();

 private:
  /// Counts the object's signals and sink calls running (notifying_).
  class Notifying;
  /// Runs `f` (an emit or the sink call) counted in notifying_: every emit
  /// and the sink call go through it.
  template <class F>
  decltype(auto) notify(F&& f);

  /// Starts what `request` (made at `now`) asks for, as step `step` (2 of
  /// 2 after the USGS series, else 1 of 1), or ends in its outcome.
  void dispatch(view::EditedRequest request, core::Time now, FetchStep step);
  /// Whether `requests` may be sent; if not, the fetch has ended HeldBack.
  [[nodiscard]] bool may_send(std::size_t requests);
  /// A USGS site's series as the series stage hands them to the sink: the
  /// id and the series as one value.
  struct FetchedSiteSeries {
    core::StationId<core::provider::Usgs> station;
    core::usgs::SiteSeries series;
  };

  void start_series(const core::StationId<core::provider::Usgs>& station);
  void on_series(std::expected<FetchedSiteSeries, fetch::Failure> fetched);
  /// `step` is the data's step: 2 of 2 after the series, else 1 of 1.
  void start_data(const core::ProviderRequest& request, FetchStep step);
  /// Starts the stall clock and, unless loading already, emits started.
  /// False when a slot of started() stopped the fetch.
  [[nodiscard]] bool begin_stage(FetchStep step);
  /// The fetch, or its stage, is over: no timer of it runs on.
  void end_stage();
  template <class Value>
  void on_data(providers::Result<Value> result);
  /// Keeps `head`'s stage (step `step`), which hands the result to
  /// `on_result` while its generation is current.
  template <class T, class F>
  void keep_stage(providers::Head<T> head, FetchStep step, F on_result);
  void on_progress(FetchGeneration generation, FetchStep step,
                   fetch::Progress progress);
  /// Tells `progress`, unless it says what was told last.
  void tell(const FetchProgress& progress);
  void on_wait_told();
  void on_stall();
  [[nodiscard]] providers::FetchOptions options() const;
  /// Stops the fetch and ends it with `result`.
  void stop_with(const FetchOutcome& result);
  void finish(FetchGeneration generation, const FetchOutcome& result);

  FetchProviders providers_;
  fetch::Priority priority_;
  AdoptSeries adopt_;
  const Clock* clock_;
  /// Of the fetch in flight.
  providers::CacheUse cache_ = providers::CacheUse::read;
  std::optional<core::Latest> latest_;
  /// Null for one that the user asked for.
  RequestBudget* budget_ = nullptr;
  /// The fetch in flight, whichever stage (§3.4 rule 2).
  providers::KeptChain pending_;
  FetchGeneration generation_;
  /// Counts keep_stage calls: a stage that ran inside keep() and started
  /// the next one has already replaced pending_, which keep_stage must
  /// not overwrite with the finished chain (the inner fetch could then not
  /// be cancelled).
  std::uint64_t stage_ = 0;
  bool loading_ = false;
  std::size_t stale_dropped_ = 0;
  /// Signals and sink calls running (nested ones count each).
  std::uint32_t notifying_ = 0;
  std::optional<SentRequest> sent_;
  StallClock stall_;
  /// Runs from a wait's beginning until it is told.
  std::unique_ptr<Timer> wait_timer_;
  /// What the fetch waits for, told or not yet.
  FetchWait waits_for_ = FetchWait::none;
  /// The current stage's progress as last told.
  FetchProgress told_;
};

}  // namespace mov::app
