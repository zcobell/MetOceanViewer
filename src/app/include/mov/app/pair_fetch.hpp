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
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/providers/chain.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

/// What is asked of the gauge beside a run's station.
struct PairQuestion {
  /// Of a network's gauge, never a project station.
  view::ObservedChoice choice;
  /// What an answer must have, to be one: a gauge that measured nothing can
  /// send its prediction alone.
  core::QuantityId wanted;
  core::TimeRange range;
  friend bool operator==(const PairQuestion&, const PairQuestion&) = default;
};

/// Nothing is asked.
struct NotAsked {
  friend constexpr bool operator==(NotAsked, NotAsked) = default;
};
/// The gauge answered, and has nothing of it at that time.
struct HasNone {
  friend constexpr bool operator==(HasNone, HasNone) = default;
};
/// Its series.
struct PairHere {
  FetchedArrival arrival;
  /// How far newer ones are, or why they did not come: these are shown still.
  std::variant<std::monostate, FetchProgress, Unanswered> newer{};
};
using PairState = std::variant<NotAsked, Loading, PairHere, HasNone, Unlisted,
                               NotOffered, Failed, Stalled, Cancelled>;

/// The fetch of the gauge beside the selected run's station: over the run's own
/// time, and beside SelectionFetch, which fetches the station that is selected.
///
/// - ask() looks into the session's answers first, as every fetch does, and
///   asks the network for what is not there: ObservedChoice::first, and where
///   the gauge has no such data its if_none. Where it has neither, HasNone. A
///   request that failed says nothing of what the gauge has.
/// - The same question over another time, of a run that the user moved, keeps
///   the series until the new ones come, as refresh() does.
/// - No answer to an earlier question arrives: ask() stops its fetch.
///
/// GUI thread. changed() can come inside ask() and refresh().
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

  /// Asks `question`, unless it is asked already; nullopt: no more.
  void ask(std::optional<PairQuestion> question);
  /// Asks the network again for what is shown, or for all of it where nothing
  /// is. Nothing while a fetch is under way.
  void refresh();
  void cancel();

  [[nodiscard]] const PairState& state() const noexcept { return state_; }
  /// Of a fetch under way.
  [[nodiscard]] std::optional<FetchProgress> progress() const;

 Q_SIGNALS:
  /// state() is another.
  void changed();

 private:
  /// Which part of ObservedChoice is asked for.
  enum class Part : std::uint8_t { first, if_none };

  // These take the question asked, question_ itself. None reads it after set(),
  // whose slots can ask another.
  /// The request for `part`; nullopt where the question has none.
  [[nodiscard]] std::optional<view::RequestState> request_for(
      const PairQuestion& question, Part part) const;
  void begin(const PairQuestion& question);
  /// The session's answer for `part`, shown; false without one.
  [[nodiscard]] bool give_saved(const PairQuestion& question, Part part);
  void fetch(const PairQuestion& question, Part part,
             providers::CacheUse cache);
  void on_progress(const FetchProgress& progress);
  void on_outcome(const FetchOutcome& outcome);
  void on_fetched(const PairQuestion& question, const Fetched& fetched);
  /// The series shown where they are of the time that is asked for; null while
  /// they only stand in until those come.
  [[nodiscard]] PairHere* here_already();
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
  view::RequestState request_;
  StationFetch fetch_;
};

}  // namespace mov::app
