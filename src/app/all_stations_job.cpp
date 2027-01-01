// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/all_stations_job.hpp"

#include <QFuture>
#include <QObject>
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>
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
#include "mov/app/gauge_work.hpp"
#include "mov/app/kept_answers.hpp"
#include "mov/app/pair_fetch.hpp"
#include "mov/app/pair_question.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/estimate.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

/// A comparison is made in both systems (gauge_work.hpp).
constexpr core::UnitSystem any_units = core::UnitSystem::metric;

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

[[nodiscard]] bool is_to_compare(const StationResult& result) {
  return std::holds_alternative<ToCompare>(result.outcome);
}

}  // namespace

bool has_numbers(const StationOutcome& outcome) noexcept {
  const auto* const compared = std::get_if<StationComparisons>(&outcome);
  // In one system they are where they are in the other.
  return compared != nullptr and compared->metric.numbers.has_value();
}

bool has_failed(const StationOutcome& outcome) noexcept {
  const auto* const why = std::get_if<Unanswered>(&outcome);
  return std::holds_alternative<fetch::Thrown>(outcome) or
         (why != nullptr and can_retry(*why));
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
    // It can wait for its network now, or no more.
    QObject::connect(lane.fetch.get(), &PairFetch::progressed, this,
                     [this] { step_.ask(); });
    return lane;
  });
}

AllStationsJob::~AllStationsJob() = default;

// ---- What is to compare -----------------------------------------------------

void AllStationsJob::go_on() {
  held_ = false;
  step_.ask();
}

bool AllStationsJob::show(AllStationsAsked asked, AllStationsPlan plan) {
  const bool same = shown_ and same_pairs(shown_->plan, plan);
  if (running_ and same and asked.time == shown_->asked.time) {
    // The tasks stay those that the lanes are at.
    shown_->asked = std::move(asked);
    go_on();
    return false;
  }
  cancel();
  held_ = false;
  shown_ = std::make_unique<Shown>(
      Shown{.asked = std::move(asked), .plan = std::move(plan)});
  answers_.keep_only_for(shown_->plan);
  if (not same) {
    news_.clear();
    drop_on_pool(std::exchange(
        results_, core::to_vector(
                      shown_->plan.pairs |
                      std::views::transform([](const StationPair& pair) {
                        return StationResult{.within = pair.covers,
                                             .outcome = ToCompare{}};
                      }))));
  }
  return not same;
}

void AllStationsJob::withdraw() {
  // First: whoever hears of the end would ask for the plan of what is new.
  news_.clear();
  cancel();
  held_ = false;
  shown_.reset();
  drop_on_pool(std::exchange(results_, {}));
}

void AllStationsJob::forget() {
  withdraw();
  answers_.clear();
}

bool AllStationsJob::is_due(std::size_t place) const {
  const StationResult& result = results_[place];
  if (is_to_compare(result) or has_failed(result.outcome)) {
    return true;
  }
  const auto within =
      time_compared(shown_->asked.time, shown_->plan.pairs[place].covers);
  return std::holds_alternative<NothingModeled>(result.outcome)
             ? within.has_value()
             : within != result.within;
}

bool AllStationsJob::is_in(Scope scope, const GaugeTask& task,
                           std::size_t place) const {
  return scope == Scope::anew ? std::holds_alternative<PairQuestion>(task.data)
                              : is_due(place);
}

AllStationsJob::Due AllStationsJob::due() const {
  const auto places = std::views::iota(std::size_t{0}, results_.size());
  return {.stations = static_cast<std::size_t>(std::ranges::count_if(
              places, [this](std::size_t place) { return is_due(place); })),
          .failed = static_cast<std::size_t>(std::ranges::count_if(
              results_, has_failed, &StationResult::outcome))};
}

fetch::RequestsByHost AllStationsJob::requests(Scope scope) const {
  fetch::RequestsByHost all{};
  if (not shown_) {
    return all;
  }
  const bool has_session = not services_.saved.good().empty();
  const core::Time now = services_.clock.now();
  const auto is_here = [&](const PairQuestion& question) {
    return scope == Scope::due and
           (answers_.find(question) != nullptr or
            (has_session and is_saved(question, services_.saved, now)));
  };
  std::ranges::for_each(shown_->plan.tasks, [&](const GaugeTask& task) {
    const auto* const question = std::get_if<PairQuestion>(&task.data);
    const bool is_asked =
        question != nullptr and
        std::ranges::any_of(
            task.pairs,
            [&](std::size_t place) { return is_in(scope, task, place); }) and
        not is_here(*question);
    if (is_asked) {
      fetch::requests_to(all, host_of(question->series.gauge)) += task.requests;
    }
  });
  return all;
}

// ---- The job ----------------------------------------------------------------

void AllStationsJob::start(Scope scope) {
  if (running_ or not shown_) {
    return;
  }
  total_ = 0;
  done_ = 0;
  // Numbers of another time would stand among the new ones.
  const auto take = [&](std::size_t at) {
    const GaugeTask& task = task_at(at);
    const auto places = core::to_vector(
        task.pairs | std::views::filter([&](std::size_t place) {
          return is_in(scope, task, place);
        }));
    std::ranges::for_each(places, [&](std::size_t place) {
      results_[place] = {.within = task.within, .outcome = ToCompare{}};
      news_.push_back(place);
    });
    total_ += places.size();
    return not places.empty();
  };
  std::ranges::copy_if(
      std::views::iota(std::size_t{0}, shown_->plan.tasks.size()),
      std::back_inserter(queue_), take);
  if (queue_.empty()) {
    return;
  }
  if (scope == Scope::anew) {
    answers_.clear();
  }
  scope_ = scope;
  ++job_;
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
    lane.doing = Lane::Doing::nothing;
    lane.fetch->ask(std::nullopt);
  });
  step_.withdraw();
}

void AllStationsJob::advance() {
  if (not running_ or held_) {
    return;
  }
  // All before the first is free: two can have asked for one gauge.
  std::ranges::for_each(lanes_, [this](Lane& lane) { take_answer(lane); });
  std::ranges::for_each(lanes_, [this](Lane& lane) { fill(lane); });
  make_way();
  const bool is_done =
      queue_.empty() and std::ranges::all_of(lanes_, [](const Lane& lane) {
        return lane.doing == Lane::Doing::nothing;
      });
  if (is_done) {
    stop();
    Q_EMIT runningChanged();
    tell_now();
  }
}

const PairQuestion* AllStationsJob::asked_by(const Lane& lane) const {
  return lane.doing == Lane::Doing::asking
             ? std::get_if<PairQuestion>(&shown_->plan.tasks[lane.task].data)
             : nullptr;
}

bool AllStationsJob::waits_out_a_pause(const Lane& lane) const {
  return asked_by(lane) != nullptr and
         lane.fetch->progress()
             .transform([](const FetchProgress& progress) {
               return progress.wait == FetchWait::server;
             })
             .value_or(false);
}

void AllStationsJob::take_answer(Lane& lane) {
  const PairQuestion* const question = asked_by(lane);
  if (question == nullptr) {
    return;
  }
  const PairState& state = lane.fetch->state();
  const auto* const here = std::get_if<PairHere>(&state);
  if (here != nullptr or std::holds_alternative<HasNone>(state)) {
    const GaugeAnswer answer{.question = *question,
                             .arrival = here != nullptr
                                            ? std::optional{here->arrival}
                                            : std::nullopt};
    lane.fetch->ask(std::nullopt);
    answers_.keep(answer);
    use(lane, answer);
  } else if (const auto why = unanswered(state)) {
    lane.fetch->ask(std::nullopt);
    end_task(lane, *why);
  }
}

void AllStationsJob::fill(Lane& lane) {
  // A loop: what a gauge turns out to have can put another one in the queue.
  while (lane.doing == Lane::Doing::nothing) {
    const auto next = next_task();
    if (not next) {
      return;
    }
    begin(lane, *next);
  }
}

void AllStationsJob::make_way() {
  const auto host = [this](const Lane& lane) {
    return host_of(asked_by(lane)->series.gauge);
  };
  // A loop: each takes what the one before has left.
  for (auto lane = lanes_.begin(); lane != lanes_.end(); ++lane) {
    const bool is_second =
        waits_out_a_pause(*lane) and
        std::any_of(lanes_.begin(), lane, [&](const Lane& other) {
          return waits_out_a_pause(other) and host(other) == host(*lane);
        });
    const auto next = is_second ? next_task() : std::nullopt;
    if (next) {
      queue_.push_front(lane->task);
      lane->doing = Lane::Doing::nothing;
      lane->fetch->ask(std::nullopt);
      begin(*lane, *next);
      fill(*lane);
    }
  }
}

bool AllStationsJob::can_begin(std::size_t task) const {
  const auto* const question =
      std::get_if<PairQuestion>(&shown_->plan.tasks[task].data);
  return std::ranges::none_of(lanes_, [&](const Lane& lane) {
    if (lane.doing != Lane::Doing::nothing and lane.task == task) {
      return true;  // a station came to it while the others are compared
    }
    const PairQuestion* const asked = asked_by(lane);
    return question != nullptr and asked != nullptr and
           (answers(*asked, *question) or
            (waits_out_a_pause(lane) and
             host_of(asked->series.gauge) == host_of(question->series.gauge)));
  });
}

std::optional<std::size_t> AllStationsJob::next_task() {
  const auto found = std::ranges::find_if(
      queue_, [this](std::size_t task) { return can_begin(task); });
  if (found == queue_.end()) {
    return std::nullopt;
  }
  const std::size_t task = *found;
  queue_.erase(found);
  return task;
}

void AllStationsJob::begin(Lane& lane, std::size_t task) {
  lane.task = task;
  lane.doing = Lane::Doing::asking;
  // By value: what is done with it can make other tasks.
  const GaugeData data = task_at(task).data;
  std::visit(
      core::Overloaded{
          [&](InFile) {
            if (auto gauge = derivation_of(services_.layers,
                                           std::get<view::ProjectStationRef>(
                                               task_at(task).gauge),
                                           any_units)) {
              compare(lane, *std::move(gauge));
            } else {
              end_task(lane, LayerGone{});
            }
          },
          [&](const PairQuestion& question) {
            if (const GaugeAnswer* const known = answers_.find(question)) {
              use(lane, GaugeAnswer{*known});
            } else {
              lane.fetch->ask(question, scope_ == Scope::anew
                                            ? providers::CacheUse::renew
                                            : providers::CacheUse::read);
            }
          },
          [&](KnownToHaveNone) { end_task(lane, GaugeHasNone{}); },
          [&](NotThatTime why) { end_task(lane, why); },
          [&](NothingModeled why) { end_task(lane, why); }},
      data);
}

void AllStationsJob::use(Lane& lane, const GaugeAnswer& answer) {
  if (answer.arrival) {
    compare(lane, derivation_of(*answer.arrival, any_units));
  } else {
    lane.doing = Lane::Doing::nothing;
    pass_over(lane.task, answer.question);
  }
}

void AllStationsJob::pass_over(std::size_t task, const PairQuestion& none) {
  AllStationsAsked& asked = shown_->asked;
  AllStationsPlan& plan = shown_->plan;
  if (not none.range.contains(task_at(task).covers)) {
    set_all(task_at(task), GaugeHasNone{});
    return;
  }
  note_without(asked.inputs, {.series = none.series, .range = none.range});
  task_at(task).data = KnownToHaveNone{};
  const std::vector<std::size_t> places =
      std::exchange(task_at(task).pairs, {});
  const StationPairs pairs{asked.inputs, plan.quantity};
  // Each to the gauge that is next, or back to this one.
  auto to = core::to_vector(
      places | std::views::transform([&](std::size_t place) {
        plan.pairs[place] =
            pairs.of(plan.pairs[place].run).value_or(plan.pairs[place]);
        news_.push_back(place);
        return add_to_task(plan, asked, place);
      }));
  std::ranges::sort(to);
  const auto again = std::ranges::unique(to);
  to.erase(again.begin(), again.end());
  std::erase_if(to, [this](std::size_t other) {
    return std::ranges::contains(queue_, other) or
           std::ranges::any_of(lanes_, [&](const Lane& lane) {
             return lane.doing == Lane::Doing::asking and lane.task == other;
           });
  });
  queue_.insert(queue_.begin(), to.begin(), to.end());
}

void AllStationsJob::compare(Lane& lane, Derivation gauge) {
  lane.doing = Lane::Doing::comparing;
  const GaugeTask& task = task_at(lane.task);
  GaugeWork work{.gauge = std::move(gauge),
                 .against = shown_->plan.against,
                 .quantity = shown_->plan.quantity,
                 .within = task.within,
                 .stations = {}};
  const auto to_compare =
      core::to_vector(task.pairs | std::views::filter([this](std::size_t at) {
                        return is_to_compare(results_[at]);
                      }));
  std::ranges::for_each(to_compare, [&](std::size_t place) {
    if (auto run = derivation_of(services_.layers,
                                 shown_->plan.pairs[place].run, any_units)) {
      work.stations.push_back({.place = place, .run = *std::move(run)});
    } else {
      set(place, LayerGone{});
    }
  });
  const auto at = static_cast<std::size_t>(&lane - lanes_.data());
  compare_on_pool(std::move(work))
      .then(this, [this, at, job = job_](QFuture<GaugeWorkResult> made) {
        GaugeWorkResult result = providers::take_finished(made);
        if (job == job_) {
          on_compared(lanes_[at], std::move(result));
        }
      });
}

void AllStationsJob::on_compared(Lane& lane, GaugeWorkResult result) {
  if (result) {
    lane.doing = Lane::Doing::nothing;
    std::ranges::for_each(*result, [this](ComparedStation& station) {
      set(station.place, std::move(station.comparisons));
    });
  } else {
    end_task(lane, result.error());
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
  std::ranges::for_each(task.pairs, [&](std::size_t place) {
    if (is_to_compare(results_[place])) {
      set(place, outcome);
    }
  });
}

void AllStationsJob::end_task(Lane& lane, const StationOutcome& outcome) {
  lane.doing = Lane::Doing::nothing;
  set_all(task_at(lane.task), outcome);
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
