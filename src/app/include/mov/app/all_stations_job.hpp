// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "mov/app/all_stations_plan.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/gauge_work.hpp"
#include "mov/app/kept_answers.hpp"
#include "mov/app/once_per_turn.hpp"
#include "mov/app/pair_fetch.hpp"
#include "mov/app/pair_question.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/estimate.hpp"

namespace mov::app {

class ProjectLayerListModel;

/// A station is not compared yet.
struct ToCompare {
  friend constexpr bool operator==(ToCompare, ToCompare) = default;
};
/// The gauge answered that it has nothing in the time to compare.
struct GaugeHasNone {
  friend constexpr bool operator==(GaugeHasNone, GaugeHasNone) = default;
};
/// The layer of the run, or that of the gauge, was gone when its turn came.
struct LayerGone {
  friend constexpr bool operator==(LayerGone, LayerGone) = default;
};
/// What came of a station: it was compared, which can end in a reason too; or
/// one cause each why it was not.
using StationOutcome =
    std::variant<ToCompare, StationComparisons, NothingModeled, NotThatTime,
                 GaugeHasNone, LayerGone, Unanswered, fetch::Thrown>;
/// Whether there are numbers.
[[nodiscard]] bool has_numbers(const StationOutcome& outcome) noexcept;
/// Whether another try can end otherwise, with nothing else changed.
[[nodiscard]] bool has_failed(const StationOutcome& outcome) noexcept;

struct StationResult {
  /// The time compared, or that would have been.
  core::TimeRange within;
  StationOutcome outcome;
};

/// The comparison of all stations of a run with their gauges, as one job: it
/// asks the gauges' networks, a few at once and behind whatever else is asked
/// (fetch::Priority::background), and compares on the pool.
///
/// - show() says what is to compare, start() starts, cancel() ends it. Another
///   plan ends it, too. From hold() until the next plan nothing is begun.
/// - It owns what it compares: what a gauge turned out not to have goes into
///   asked().inputs and into the plan, and nowhere else.
/// - What a gauge answered is kept, as far as KeptAnswers has room, until
///   forget(): a start with a time that the answers cover sends nothing.
/// - A gauge that has nothing of a station's whole time is no partner any more:
///   the next one near takes its place, as in Details. Of a shorter time that
///   says nothing of the gauge.
/// - A gauge is asked by one lane at a time. Of a network that asked for a
///   pause only one lane waits: the others go on with the other networks.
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
  /// Which of the stations a start is for.
  enum class Scope : std::uint8_t {
    /// Those not compared over the plan's time, and those that failed.
    due,
    /// All whose gauge a network has: it is asked anew, whatever is known.
    anew,
  };
  /// The stations that Scope::due is for.
  struct Due {
    std::size_t stations = 0;
    /// Those of them that failed.
    std::size_t failed = 0;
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

  /// Another plan is being made: nothing is begun until show() or go_on().
  void hold() noexcept { held_ = true; }
  /// It came to nothing, and the last one stands.
  void go_on();
  /// `plan` was made of `asked`. Ends the job, unless it is of the same. The
  /// results stay as they are where the plan only has another time: each says
  /// which time it is of. Whether they are new, and then none has an outcome.
  [[nodiscard]] bool show(AllStationsAsked asked, AllStationsPlan plan);
  void start(Scope scope);
  /// Ends the job: what is compared stays.
  void cancel();
  /// Ends it without a plan, and without results. The answers stay.
  void withdraw();
  /// The same, and no answer is kept.
  void forget();

  [[nodiscard]] bool running() const noexcept { return running_; }
  /// What the plan was made of; null without one.
  [[nodiscard]] const AllStationsAsked* asked() const noexcept {
    return shown_ ? &shown_->asked : nullptr;
  }
  /// Its pairs are those that the gauges' answers made of them.
  [[nodiscard]] const AllStationsPlan* plan() const noexcept {
    return shown_ ? &shown_->plan : nullptr;
  }
  /// One for each of plan()'s pairs.
  [[nodiscard]] std::span<const StationResult> outcomes() const noexcept {
    return results_;
  }
  /// The places in outcomes() that are others since the last call.
  [[nodiscard]] std::vector<std::size_t> take_news();
  [[nodiscard]] Due due() const;
  /// The requests that a start would send at least. O(n) in the stations, each
  /// of which is looked for in the open session's answers.
  [[nodiscard]] fetch::RequestsByHost requests(Scope scope) const;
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
  /// What is compared.
  struct Shown {
    AllStationsAsked asked;
    AllStationsPlan plan;
  };
  /// Does one task at a time.
  struct Lane {
    enum class Doing : std::uint8_t { nothing, asking, comparing };
    std::unique_ptr<PairFetch> fetch;
    Doing doing = Doing::nothing;
    /// Its place in the plan's tasks, unless it does nothing.
    std::size_t task = 0;
  };

  [[nodiscard]] GaugeTask& task_at(std::size_t task) {
    return shown_->plan.tasks[task];
  }
  /// Whether a start of `scope` compares the station at `place` of `task`.
  [[nodiscard]] bool is_in(Scope scope, const GaugeTask& task,
                           std::size_t place) const;
  [[nodiscard]] bool is_due(std::size_t place) const;

  /// Takes what has come, and gives the free lanes their next gauges.
  void advance();
  void take_answer(Lane& lane);
  /// Starts tasks until one takes the lane's time, or none can begin.
  void fill(Lane& lane);
  /// Of several lanes that wait for one network's pause to end, all but one
  /// take a gauge of another network, if there is one.
  void make_way();
  /// Takes the first task that can begin out of the queue; nullopt for none.
  [[nodiscard]] std::optional<std::size_t> next_task();
  [[nodiscard]] bool can_begin(std::size_t task) const;
  /// What `lane` waits for an answer to; null for nothing.
  [[nodiscard]] const PairQuestion* asked_by(const Lane& lane) const;
  [[nodiscard]] bool waits_out_a_pause(const Lane& lane) const;
  void begin(Lane& lane, std::size_t task);
  void use(Lane& lane, const GaugeAnswer& answer);
  /// The gauge of `task` has nothing of what `none` asked.
  void pass_over(std::size_t task, const PairQuestion& none);
  void compare(Lane& lane, Derivation gauge);
  void on_compared(Lane& lane, GaugeWorkResult result);
  void set(std::size_t place, StationOutcome outcome);
  /// Of all stations of `lane`'s task that are not compared yet; it is done.
  void end_task(Lane& lane, const StationOutcome& outcome);
  void set_all(const GaugeTask& task, const StationOutcome& outcome);
  /// Stops what is under way, without a word.
  void stop();
  void tell_later();
  void tell_now();

  Services services_;
  /// Null before the first show() and after withdraw().
  std::unique_ptr<Shown> shown_;
  std::vector<StationResult> results_;
  std::vector<std::size_t> news_;
  KeptAnswers answers_;
  std::vector<Lane> lanes_;
  /// Places in the plan's tasks.
  std::deque<std::size_t> queue_;
  bool held_ = false;
  bool running_ = false;
  /// Of the job that was started last.
  Scope scope_ = Scope::due;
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
