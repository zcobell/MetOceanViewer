// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "mov/app/all_stations_plan.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/comparison_words.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/gauge_comparison.hpp"
#include "mov/app/once_per_turn.hpp"
#include "mov/app/pair_fetch.hpp"
#include "mov/app/pair_question.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/fetch/error.hpp"
#include "mov/view/pairing.hpp"

namespace mov::app {

class ProjectLayerListModel;

/// A station is not compared yet.
struct ToCompare {
  friend constexpr bool operator==(ToCompare, ToCompare) = default;
};
/// The gauge, or the run, has nothing in the time to compare.
struct NoDataThen {
  friend constexpr bool operator==(NoDataThen, NoDataThen) = default;
};
/// What came of a station. The gauge was not asked (NotThatTime), did not
/// answer, or has nothing; or it was compared, which can end in a reason too;
/// or the memory ran out.
using StationOutcome = std::variant<ToCompare, StationComparison, NoDataThen,
                                    NotThatTime, Unanswered, fetch::Thrown>;
/// Whether there are numbers.
[[nodiscard]] bool has_numbers(const StationOutcome& outcome) noexcept;

struct StationResult {
  StationPair pair;
  /// The time compared, or that would have been.
  core::TimeRange within;
  StationOutcome outcome;
};

/// The comparison of all stations of a run with their gauges, as one job: it
/// asks the gauges' networks, a few at once and behind whatever else is asked
/// (fetch::Priority::background), and compares on the pool.
///
/// - show() says what is to compare, start() starts, cancel() ends it. Another
///   plan ends it, too.
/// - What a gauge answered is kept until forget(): a start with a time that the
///   answers cover sends nothing.
/// - A gauge that has nothing of a station's whole time is no partner any more:
///   the next one near takes its place, as in Details. Of a shorter time that
///   says nothing of the gauge.
/// - A request that fails is that station's outcome, and the others go on.
///
/// GUI thread.
class AllStationsJob : public QObject {
  Q_OBJECT

 public:
  /// Each must outlive the object.
  struct Services {
    const ProjectLayerListModel& layers;
    SavedAnswers& saved;
    FetchProviders providers;
    const Clock& clock;
    TimerSource& timers;
  };
  /// In what the numbers are told.
  struct Display {
    core::UnitSystem units;
    comparison_words::Times times;
  };
  /// The gauges that are asked or compared at once.
  static constexpr std::size_t lanes = 6;
  /// changed() is not told more often.
  static constexpr std::chrono::milliseconds news_interval{250};

  explicit AllStationsJob(const Services& services, QObject* parent = nullptr);
  AllStationsJob(const AllStationsJob&) = delete;
  AllStationsJob& operator=(const AllStationsJob&) = delete;
  AllStationsJob(AllStationsJob&&) = delete;
  AllStationsJob& operator=(AllStationsJob&&) = delete;
  ~AllStationsJob() override;

  /// `plan` was made of `asked`. Ends the job, unless it is of the same. The
  /// results stay as they are where the plan only has another time: each says
  /// which time it is of. Whether they are new, and then none has an outcome.
  [[nodiscard]] bool show(AllStationsAsked asked, AllStationsPlan plan);
  /// Compares what has no numbers of the plan's time yet, in `display`.
  void start(const Display& display);
  /// Ends the job: what is compared stays.
  void cancel();
  /// The same, and every result is ToCompare again, without a word.
  void clear();
  /// The same without a plan, and no answer is kept.
  void forget();

  [[nodiscard]] bool running() const noexcept { return running_; }
  /// What the plan was made of; null without one.
  [[nodiscard]] const AllStationsAsked* asked() const noexcept {
    return shown_ ? &shown_->asked : nullptr;
  }
  [[nodiscard]] const AllStationsPlan* plan() const noexcept {
    return shown_ ? &shown_->plan : nullptr;
  }
  /// One for each of the plan's pairs. The gauge can be another than the
  /// plan's.
  [[nodiscard]] std::span<const StationResult> outcomes() const noexcept {
    return results_;
  }
  /// The places in outcomes() that are others since the last call.
  [[nodiscard]] std::vector<std::size_t> take_news();
  /// The requests that start() would send at least.
  [[nodiscard]] std::size_t requests() const;
  /// Whether start() has something to do.
  [[nodiscard]] bool has_work() const;
  /// The stations that the running job started with, and those of them that are
  /// done.
  [[nodiscard]] std::size_t total() const noexcept { return total_; }
  [[nodiscard]] std::size_t done() const noexcept { return done_; }

 Q_SIGNALS:
  /// There are news, or done() is another.
  void changed();
  /// running() is another.
  void runningChanged();

 private:
  /// What a gauge said to a question: its series, or nullopt for HasNone.
  struct Answer {
    PairQuestion question;
    std::optional<FetchedArrival> arrival;
  };
  /// What is compared.
  struct Shown {
    AllStationsAsked asked;
    AllStationsPlan plan;
  };
  /// A gauge that is asked or compared; a free lane has no task.
  struct Lane {
    std::unique_ptr<PairFetch> fetch;
    std::unique_ptr<GaugeTask> task{};
  };

  [[nodiscard]] bool is_due(std::size_t place) const;
  /// The tasks of the plan, as far as their stations are due.
  [[nodiscard]] std::vector<GaugeTask> due_tasks() const;
  /// The kept answer that covers `question`; null without one.
  [[nodiscard]] const Answer* answer_to(const PairQuestion& question) const;

  /// Takes what has come, and gives the free lanes their next gauges.
  void advance();
  void take_answer(Lane& lane);
  /// Starts tasks until one takes the lane's time, or none is left.
  void fill(Lane& lane);
  void begin(Lane& lane, GaugeTask task);
  void use(Lane& lane, const Answer& answer);
  /// The gauge of `task` has nothing of what `none` asked.
  void pass_over(const GaugeTask& task, const PairQuestion& none);
  void compare(Lane& lane, Derivation gauge);
  void on_compared(std::size_t lane, const GaugeComparisonResult& result);
  void set(std::size_t place, StationOutcome outcome);
  void set_all(const GaugeTask& task, const StationOutcome& outcome);
  /// Stops what is under way, without a word.
  void stop();
  void tell_later();
  void tell_now();
  [[nodiscard]] std::optional<Derivation> of_layer(
      const view::ProjectStationRef& station) const;

  Services services_;
  /// Null before the first show() and after forget().
  std::unique_ptr<Shown> shown_;
  /// Of the job that was started last.
  Display display_{};
  std::vector<StationResult> results_;
  std::vector<std::size_t> news_;
  std::map<view::SeriesOfGauge, std::vector<Answer>> answers_;
  std::vector<Lane> lanes_;
  std::deque<GaugeTask> queue_;
  bool running_ = false;
  std::size_t total_ = 0;
  std::size_t done_ = 0;
  /// Counts the jobs, so that what one left on the pool is not taken for the
  /// next one's.
  std::uint64_t job_ = 0;
  std::unique_ptr<Timer> tell_;
  /// Not at once: what came can come inside what asked for it, and then a run
  /// of thousands of stations would call as deep.
  OncePerTurn step_{*this, [this] { advance(); }};
};

}  // namespace mov::app
