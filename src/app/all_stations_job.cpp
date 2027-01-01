// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/all_stations_job.hpp"

#include <QFuture>
#include <QObject>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <iterator>
#include <memory>
#include <numeric>
#include <optional>
#include <ranges>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/all_stations_plan.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/gauge_comparison.hpp"
#include "mov/app/pair_fetch.hpp"
#include "mov/app/pair_question.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

[[nodiscard]] bool covers(const core::TimeRange& all,
                          const core::TimeRange& part) {
  return all.begin() <= part.begin() and part.end() <= all.end();
}

/// The state of a gauge's fetch that ended without an answer.
[[nodiscard]] std::optional<Unanswered> unanswered(const PairState& state) {
  return std::visit(
      []<class S>(const S& ended) -> std::optional<Unanswered> {
        if constexpr (std::is_constructible_v<Unanswered, const S&>) {
          return ended;
        } else {
          return std::nullopt;
        }
      },
      state);
}

[[nodiscard]] Derivation derivation_of(const FetchedArrival& arrival,
                                       core::UnitSystem units) {
  const auto* const buoy =
      std::get_if<view::NdbcChoice>(&arrival.request.station);
  return {.source = source_of(arrival),
          .inputs = {.units = units,
                     .column = buoy != nullptr ? buoy->column : std::nullopt}};
}

}  // namespace

bool has_numbers(const StationOutcome& outcome) noexcept {
  const auto* const compared = std::get_if<StationComparison>(&outcome);
  return compared != nullptr and compared->numbers.has_value();
}

AllStationsJob::AllStationsJob(const Services& services, QObject* parent)
    : QObject{parent},
      services_{services},
      tell_{services.timers.make_timer([this] { tell_now(); })} {
  std::ranges::generate_n(std::back_inserter(lanes_), lanes, [this] {
    Lane lane{.fetch = std::make_unique<PairFetch>(
                  services_.providers, services_.saved, services_.clock,
                  services_.timers, fetch::Priority::background)};
    QObject::connect(lane.fetch.get(), &PairFetch::changed, this,
                     [this] { step_.ask(); });
    return lane;
  });
}

AllStationsJob::~AllStationsJob() = default;

// ---- What is to compare -----------------------------------------------------

bool AllStationsJob::show(AllStationsAsked asked, AllStationsPlan plan) {
  const bool same = shown_ and same_pairs(shown_->plan, plan);
  if (running_ and same and asked.time == shown_->asked.time) {
    return false;
  }
  cancel();
  shown_ = std::make_unique<Shown>(
      Shown{.asked = std::move(asked), .plan = std::move(plan)});
  if (not same) {
    clear();
  }
  return not same;
}

void AllStationsJob::clear() {
  cancel();
  news_.clear();
  drop_on_pool(std::exchange(results_, {}));
  if (not shown_) {
    return;
  }
  results_ = core::to_vector(
      shown_->plan.pairs | std::views::transform([](const StationPair& pair) {
        return StationResult{
            .pair = pair, .within = pair.covers, .outcome = ToCompare{}};
      }));
}

void AllStationsJob::forget() {
  shown_.reset();
  clear();
  drop_on_pool(std::exchange(answers_, {}));
}

bool AllStationsJob::is_due(std::size_t place) const {
  const StationResult& result = results_[place];
  const auto within = time_compared(shown_->asked.time, result.pair.covers);
  return not has_numbers(result.outcome) or within != result.within;
}

std::vector<GaugeTask> AllStationsJob::due_tasks() const {
  std::vector<GaugeTask> due;
  std::ranges::copy_if(
      shown_->plan.tasks, std::back_inserter(due),
      [this](const GaugeTask& task) {
        return std::ranges::any_of(
            task.pairs, [this](std::size_t place) { return is_due(place); });
      });
  return due;
}

const AllStationsJob::Answer* AllStationsJob::answer_to(
    const PairQuestion& question) const {
  const auto of_gauge = answers_.find(question.series);
  if (of_gauge == answers_.end()) {
    return nullptr;
  }
  const auto found =
      std::ranges::find_if(of_gauge->second, [&](const Answer& answer) {
        return same_series(answer.question, question) and
               covers(answer.question.range, question.range);
      });
  return found != of_gauge->second.end() ? &*found : nullptr;
}

std::size_t AllStationsJob::requests() const {
  if (not shown_) {
    return 0;
  }
  const bool has_session = not services_.saved.good().empty();
  const core::Time now = services_.clock.now();
  const auto of = [&](const GaugeTask& task) {
    const auto* const question = std::get_if<PairQuestion>(&task.data);
    const bool is_here =
        question == nullptr or answer_to(*question) != nullptr or
        (has_session and is_saved(*question, services_.saved, now));
    return is_here ? std::size_t{0} : task.requests;
  };
  return std::ranges::fold_left(due_tasks() | std::views::transform(of),
                                std::size_t{0}, std::plus{});
}

bool AllStationsJob::has_work() const {
  return shown_ and std::ranges::any_of(
                        std::views::iota(std::size_t{0}, results_.size()),
                        [this](std::size_t place) { return is_due(place); });
}

// ---- The job ----------------------------------------------------------------

void AllStationsJob::start(const Display& display) {
  if (running_ or not has_work()) {
    return;
  }
  display_ = display;
  ++job_;
  std::vector<GaugeTask> due = due_tasks();
  // Numbers of another time would stand among the new ones.
  std::ranges::for_each(due, [this](const GaugeTask& task) {
    std::ranges::for_each(task.pairs, [&](std::size_t place) {
      StationResult& result = results_[place];
      result.pair = shown_->plan.pairs[place];
      result.within = task.within;
      result.outcome = ToCompare{};
      news_.push_back(place);
    });
  });
  total_ = std::transform_reduce(
      due.begin(), due.end(), std::size_t{0}, std::plus{},
      [](const GaugeTask& task) { return task.pairs.size(); });
  done_ = 0;
  queue_.assign(std::make_move_iterator(due.begin()),
                std::make_move_iterator(due.end()));
  running_ = true;
  Q_EMIT runningChanged();
  tell_now();
  step_.ask();
}

void AllStationsJob::cancel() {
  if (not running_) {
    return;
  }
  stop();
  Q_EMIT runningChanged();
  tell_now();
}

void AllStationsJob::stop() {
  running_ = false;
  ++job_;
  queue_.clear();
  std::ranges::for_each(lanes_, [](Lane& lane) {
    lane.task.reset();
    lane.fetch->ask(std::nullopt);
  });
  step_.withdraw();
}

void AllStationsJob::advance() {
  if (not running_) {
    return;
  }
  std::ranges::for_each(lanes_, [this](Lane& lane) {
    take_answer(lane);
    fill(lane);
  });
  const bool is_done = std::ranges::none_of(
      lanes_, [](const Lane& lane) { return lane.task != nullptr; });
  if (is_done) {
    stop();
    Q_EMIT runningChanged();
    tell_now();
  }
}

void AllStationsJob::take_answer(Lane& lane) {
  if (not lane.task) {
    return;
  }
  const PairState& state = lane.fetch->state();
  const auto* const question = std::get_if<PairQuestion>(&lane.task->data);
  const auto* const here = std::get_if<PairHere>(&state);
  if (question == nullptr) {
    return;  // its data are of a file
  }
  if (here != nullptr or std::holds_alternative<HasNone>(state)) {
    std::vector<Answer>& of_gauge = answers_[question->series];
    of_gauge.push_back({.question = *question,
                        .arrival = here != nullptr
                                       ? std::optional{here->arrival}
                                       : std::nullopt});
    const Answer answer = of_gauge.back();
    lane.fetch->ask(std::nullopt);
    use(lane, answer);
  } else if (const auto why = unanswered(state)) {
    lane.fetch->ask(std::nullopt);
    set_all(*std::exchange(lane.task, nullptr), *why);
  }
}

void AllStationsJob::fill(Lane& lane) {
  // A loop: what a gauge turns out to have can put another one in the queue.
  while (not lane.task and not queue_.empty()) {
    GaugeTask next = std::move(queue_.front());
    queue_.pop_front();
    begin(lane, std::move(next));
  }
}

void AllStationsJob::begin(Lane& lane, GaugeTask task) {
  lane.task = std::make_unique<GaugeTask>(std::move(task));
  // By value: what is done with it can end the task.
  const GaugeData data = lane.task->data;
  std::visit(
      core::Overloaded{
          [&](InFile) {
            const StationPair& pair = results_[lane.task->pairs.front()].pair;
            const auto gauge =
                of_layer(std::get<view::ProjectStationRef>(pair.gauge.station));
            if (gauge) {
              compare(lane, *gauge);
            } else {
              set_all(*std::exchange(lane.task, nullptr), NoDataThen{});
            }
          },
          [&](const PairQuestion& question) {
            if (const Answer* const known = answer_to(question)) {
              use(lane, Answer{*known});
            } else {
              lane.fetch->ask(question);
            }
          },
          [&](NotThatTime why) {
            set_all(*std::exchange(lane.task, nullptr), why);
          },
          [&](NothingModeled) {
            set_all(*std::exchange(lane.task, nullptr), NoDataThen{});
          }},
      data);
}

void AllStationsJob::use(Lane& lane, const Answer& answer) {
  if (answer.arrival) {
    compare(lane, derivation_of(*answer.arrival, display_.units));
  } else {
    pass_over(*std::exchange(lane.task, nullptr), answer.question);
  }
}

void AllStationsJob::pass_over(const GaugeTask& task,
                               const PairQuestion& none) {
  // The stations of a task cover one time.
  if (not covers(none.range, results_[task.pairs.front()].pair.covers)) {
    set_all(task, NoDataThen{});
    return;
  }
  shown_->asked.inputs.without[none.series].push_back(none.range);
  std::vector<std::size_t> again;
  std::ranges::for_each(task.pairs, [&](std::size_t place) {
    StationPair& pair = results_[place].pair;
    const auto next =
        station_pair(shown_->asked.inputs, pair.run, shown_->plan.quantity);
    if (next and next->gauge.station != pair.gauge.station) {
      pair = *next;
      again.push_back(place);
      news_.push_back(place);
    } else {
      set(place, NoDataThen{});
    }
  });
  const auto pairs =
      core::to_vector(results_ | std::views::transform(&StationResult::pair));
  std::ranges::move(gauge_tasks(shown_->asked, pairs, again),
                    std::front_inserter(queue_));
}

std::optional<Derivation> AllStationsJob::of_layer(
    const view::ProjectStationRef& station) const {
  return series_of(services_.layers, station)
      .transform([this](ProjectSeries series) {
        return Derivation{
            .source = std::move(series),
            .inputs = {.units = display_.units, .column = std::nullopt}};
      });
}

void AllStationsJob::compare(Lane& lane, Derivation gauge) {
  const GaugeTask& task = *lane.task;
  const ProjectLayer* const run = services_.layers.find(shown_->asked.run);
  GaugeComparison work{
      .gauge = std::move(gauge),
      .against = results_[task.pairs.front()].pair.gauge.against,
      .quantity = shown_->plan.quantity,
      .within = task.within,
      .stations = core::filter_map(task.pairs,
                                   [this](std::size_t place) {
                                     return of_layer(results_[place].pair.run);
                                   }),
      .run = run != nullptr ? run->name : QString{},
      .times = display_.times};
  const auto place = static_cast<std::size_t>(&lane - lanes_.data());
  compare_on_pool(std::move(work))
      .then(
          this, [this, place, job = job_](QFuture<GaugeComparisonResult> made) {
            const GaugeComparisonResult result = providers::take_finished(made);
            if (job == job_) {
              on_compared(place, result);
            }
          });
}

void AllStationsJob::on_compared(std::size_t lane,
                                 const GaugeComparisonResult& result) {
  const GaugeTask task = *std::exchange(lanes_[lane].task, nullptr);
  if (result and result->size() == task.pairs.size()) {
    std::ranges::for_each(
        std::views::iota(std::size_t{0}, task.pairs.size()),
        [&](std::size_t i) { set(task.pairs[i], (*result)[i]); });
  } else {
    set_all(task, result ? StationOutcome{NoDataThen{}}
                         : StationOutcome{result.error()});
  }
  step_.ask();
}

// ---- What came of it --------------------------------------------------------

void AllStationsJob::set(std::size_t place, StationOutcome outcome) {
  results_[place].outcome = std::move(outcome);
  news_.push_back(place);
  ++done_;
  tell_later();
}

void AllStationsJob::set_all(const GaugeTask& task,
                             const StationOutcome& outcome) {
  std::ranges::for_each(task.pairs,
                        [&](std::size_t place) { set(place, outcome); });
}

std::vector<std::size_t> AllStationsJob::take_news() {
  std::vector<std::size_t> news = std::exchange(news_, {});
  std::ranges::sort(news);
  const auto again = std::ranges::unique(news);
  news.erase(again.begin(), again.end());
  return news;
}

void AllStationsJob::tell_later() {
  if (not tell_->active()) {
    tell_->start(news_interval);
  }
}

void AllStationsJob::tell_now() {
  tell_->stop();
  Q_EMIT changed();
}

}  // namespace mov::app
