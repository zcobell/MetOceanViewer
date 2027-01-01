// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <cstdint>
#include <memory>
#include <optional>
#include <variant>

#include "mov/app/clock.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/providers/chain.hpp"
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

/// Nothing is asked.
struct NotAsked {
  friend constexpr bool operator==(NotAsked, NotAsked) = default;
};
/// Its series, of the time that is asked for.
struct PairHere {
  FetchedArrival arrival;
  /// How far newer ones are, or why they did not come: these are shown still.
  std::variant<std::monostate, FetchProgress, WhyNotRefreshed> newer{};
};
/// Its series of another time, of a run that the user moved since: they stand
/// in until those of its time come.
struct StandsIn {
  FetchedArrival arrival;
  FetchProgress progress{};
};
/// HasNone (run_pairs.hpp): the gauge answered, and has nothing of it then.
using PairState =
    std::variant<NotAsked, Loading, PairHere, StandsIn, HasNone, Unlisted,
                 NotOffered, Failed, Stalled, Cancelled, HeldBack>;

/// The fetch of the gauge beside the selected run's station: over the run's own
/// time, and beside SelectionFetch, which fetches the station that is selected.
///
/// - ask() looks into the session's answers first, as every fetch does, and
///   asks the network for what is not there, from the event loop's next turn
///   on: of gauges that are asked for one after the other in one turn, only the
///   last is sent for. It asks for ObservedChoice::first, and where the gauge
///   has no such data for its if_none. Where it has neither, HasNone. A request
///   that failed says nothing of what the gauge has.
/// - The same series over another time stand in until the new ones come.
/// - No answer to an earlier question arrives: ask() stops its fetch.
/// - Hourly values that came for want of six-minute ones (if_none) stay what
///   refresh() asks for, though the gauge may have the others by now.
///
/// GUI thread. The signals can come inside ask(), refresh() and cancel().
class PairFetch : public QObject {
  Q_OBJECT

 public:
  /// Each must outlive the object.
  PairFetch(FetchProviders providers, SavedAnswers& saved, const Clock& clock,
            TimerSource& timers, QObject* parent = nullptr);
  PairFetch(const PairFetch&) = delete;
  PairFetch& operator=(const PairFetch&) = delete;
  PairFetch(PairFetch&&) = delete;
  PairFetch& operator=(PairFetch&&) = delete;
  ~PairFetch() override;

  /// Asks `question`, unless it is asked already; nullopt: no more. With
  /// `renew` neither the session's answers nor those that the providers kept
  /// will do. `budget` is StationFetch::start's, until refresh().
  void ask(std::optional<PairQuestion> question,
           providers::CacheUse cache = providers::CacheUse::read,
           RequestBudget* budget = nullptr);
  /// Asks the network again for what is shown, or for all of it where nothing
  /// is. Nothing while a fetch is under way.
  void refresh();
  /// Ends the fetch under way, or the one that is to start.
  void cancel();

  [[nodiscard]] const PairState& state() const noexcept { return state_; }
  /// The series shown, of the time asked for or standing in; null without.
  [[nodiscard]] const FetchedArrival* arrival() const noexcept;
  /// Of a fetch under way.
  [[nodiscard]] std::optional<FetchProgress> progress() const;

 Q_SIGNALS:
  /// state() is another, or has other series.
  void changed();
  /// Only progress(), or PairHere::newer, is another.
  void progressed();

 private:
  /// Which part of ObservedChoice is asked for.
  enum class Part : std::uint8_t { first, if_none };

  // These take the question asked, question_ itself. None reads it after a
  // signal, whose slots can ask another.
  /// The request for `part`; nullopt where the question has none.
  [[nodiscard]] std::optional<view::RequestState> request_for(
      const PairQuestion& question, Part part) const;
  /// Shows the session's answer, or has the network asked in the next turn.
  void begin(const PairQuestion& question);
  /// The session's answer for `part`, shown; false without one.
  [[nodiscard]] bool give_saved(const PairQuestion& question, Part part);
  void fetch(const PairQuestion& question, Part part);
  /// No fetch is under way any more, nor to start.
  void stop();
  void on_progress(const FetchProgress& progress);
  void on_outcome(const FetchOutcome& outcome);
  void on_fetched(const PairQuestion& question, const Fetched& fetched);
  /// The gauge has nothing of the part asked for.
  void on_nothing(const PairQuestion& question);
  void end_without_data(Unanswered why);
  void set(PairState state);
  [[nodiscard]] view::EditedRequest adopt(
      const core::StationId<core::provider::Usgs>& station,
      core::usgs::SiteSeries series, core::Time now);

  SavedAnswers* saved_;
  const Clock* clock_;
  std::optional<PairQuestion> question_;
  PairState state_;
  /// Of the fetch under way, or of the series shown.
  Part part_ = Part::first;
  providers::CacheUse cache_ = providers::CacheUse::read;
  RequestBudget* budget_ = nullptr;
  view::RequestState request_;
  StationFetch fetch_;
  /// Runs until the network is asked.
  std::unique_ptr<Timer> start_;
};

}  // namespace mov::app
