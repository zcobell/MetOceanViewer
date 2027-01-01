// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/pair_fetch.hpp"

#include <QObject>
#include <QtCore/QtLogging>
#include <chrono>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/data_state.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/pair_question.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/providers/chain.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/usgs_series_menu.hpp"

namespace mov::app {

namespace {

/// What an answer about `series` has a value of.
[[nodiscard]] core::QuantityId wanted_of(const view::GaugeSeries& series) {
  return std::visit(
      core::Overloaded{
          [](core::Quantity quantity) { return core::QuantityId{quantity}; },
          [](view::PredictedTide) {
            return core::QuantityId{core::Quantity::water_level_prediction};
          }},
      series);
}

/// The series that `choice` asks a USGS site for: the one to choose once its
/// menu is there, or the one that is chosen. nullopt for any other choice.
[[nodiscard]] std::optional<core::usgs::ByParameter> asked_of_site(
    const view::StationChoice& choice) {
  const auto* const usgs = std::get_if<view::UsgsChoice>(&choice);
  return usgs == nullptr ? std::nullopt
                         : std::visit(core::Overloaded{
                                          [](const view::UsgsPending& pending) {
                                            return pending.wish;
                                          },
                                          [](const view::UsgsSeriesMenu& menu) {
                                            return menu.chosen_series();
                                          }},
                                      usgs->series);
}

/// `choice` with the series of USGS site `station`, if it is its choice.
[[nodiscard]] view::StationChoice with_series(
    const view::StationChoice& choice,
    const core::StationId<core::provider::Usgs>& station,
    core::usgs::SiteSeries series, core::Time now) {
  return view::adopt_series(choice, station, std::move(series),
                            std::chrono::floor<std::chrono::days>(now))
      .value_or(choice);
}

/// The request for `choice` over `range`, with the series that the session has
/// of a USGS site.
[[nodiscard]] view::RequestState request_with(const view::MemberChoice& choice,
                                              const core::TimeRange& range,
                                              const SavedAnswers& saved,
                                              core::Time now) {
  view::RequestState request = pair_request(choice, range);
  if (const view::UsgsAnswer* const site = saved.series_for(choice)) {
    view::StationChoice listed = with_series(
        request.station, core::StationId{site->station}, site->site, now);
    // The session's list can be old: without the series the site is asked.
    const auto series = asked_of_site(request.station);
    if (not series or asked_of_site(listed) == series) {
      request.station = std::move(listed);
    }
  }
  return request;
}

/// What the session knows of a question.
struct InSession {
  view::RequestState request;
  SharedAnswer answer;  ///< never null
};
/// The session's answer to `request`, if it has a value of `series`.
[[nodiscard]] std::optional<InSession> in_session(
    view::RequestState request, const view::GaugeSeries& series,
    const SavedAnswers& saved) {
  const auto asked = view::question_of(request);
  SharedAnswer answer = asked ? saved.find(*asked) : nullptr;
  return answer != nullptr and has_value_of(answer, wanted_of(series))
             ? std::optional{InSession{.request = std::move(request),
                                       .answer = std::move(answer)}}
             : std::nullopt;
}

/// A fault of the program, as a fetch ends in it.
[[nodiscard]] Failed task_failed() {
  return {.failure = {.error = fetch::TaskFailed{}, .unit = std::nullopt}};
}

}  // namespace

bool is_saved(const PairQuestion& question, const SavedAnswers& saved,
              core::Time now) {
  const auto known = [&](const view::MemberChoice& choice) {
    return in_session(request_with(choice, question.range, saved, now),
                      question.series.series, saved)
        .has_value();
  };
  return known(question.choice.first) or
         question.choice.if_none.transform(known).value_or(false);
}

PairFetch::PairFetch(FetchProviders providers, SavedAnswers& saved,
                     const Clock& clock, TimerSource& timers,
                     fetch::Priority priority, QObject* parent)
    : QObject{parent},
      saved_{&saved},
      clock_{&clock},
      fetch_{providers, priority,
             [this](const core::StationId<core::provider::Usgs>& station,
                    core::usgs::SiteSeries series, core::Time now) {
               return adopt(station, std::move(series), now);
             },
             clock, timers},
      start_{timers.make_timer([this] {
        if (question_) {
          fetch(*question_, Part::first);
        }
      })} {
  QObject::connect(&fetch_, &StationFetch::started, this,
                   [this] { on_progress({}); });
  QObject::connect(&fetch_, &StationFetch::progressed, this,
                   [this](FetchGeneration /*generation*/,
                          const FetchProgress& now) { on_progress(now); });
  QObject::connect(
      &fetch_, &StationFetch::outcome, this,
      [this](FetchGeneration /*generation*/, const FetchOutcome& outcome) {
        on_outcome(outcome);
      });
  // Another session: what is shown was the last one's.
  QObject::connect(saved_, &SavedAnswers::replaced, this, [this] {
    auto question = std::exchange(question_, std::nullopt);
    drop_on_pool(std::exchange(state_, NotAsked{}));
    // The budget was the last session's.
    ask(std::move(question));
  });
}

PairFetch::~PairFetch() = default;

void PairFetch::ask(std::optional<PairQuestion> question,
                    providers::CacheUse cache, RequestBudget* budget) {
  if (question == question_) {
    return;
  }
  const bool other_time =
      question and question_ and same_series(*question, *question_);
  question_ = std::move(question);
  cache_ = cache;
  budget_ = budget;
  stop();
  if (not question_) {
    set(NotAsked{});
    return;
  }
  const FetchedArrival* const shown = other_time ? arrival() : nullptr;
  if (shown == nullptr) {
    begin(*question_);
  } else if (shown->requested == question_->range) {
    set(PairHere{.arrival = *shown,
                 .newer = {}});  // the run is back where it was
  } else {
    state_ = StandsIn{.arrival = *shown};
    begin(*question_);
  }
}

void PairFetch::refresh() {
  if (not question_ or progress()) {
    return;
  }
  cache_ = providers::CacheUse::renew;
  budget_ = nullptr;
  fetch(*question_,
        std::holds_alternative<PairHere>(state_) ? part_ : Part::first);
}

void PairFetch::cancel() {
  if (start_->active()) {
    start_->stop();
    end_without_data(Cancelled{});
  } else {
    fetch_.cancel();
  }
}

void PairFetch::stop() {
  start_->stop();
  fetch_.stop();
}

const FetchedArrival* PairFetch::arrival() const noexcept {
  if (const auto* const here = std::get_if<PairHere>(&state_)) {
    return &here->arrival;
  }
  const auto* const other = std::get_if<StandsIn>(&state_);
  return other != nullptr ? &other->arrival : nullptr;
}

std::optional<FetchProgress> PairFetch::progress() const {
  return std::visit(
      core::Overloaded{
          [](const Loading& loading) {
            return std::optional{loading.progress};
          },
          [](const StandsIn& other) { return std::optional{other.progress}; },
          [](const PairHere& here) {
            const auto* const newer = std::get_if<FetchProgress>(&here.newer);
            return newer != nullptr ? std::optional{*newer} : std::nullopt;
          },
          [](const auto&) { return std::optional<FetchProgress>{}; }},
      state_);
}

std::optional<view::RequestState> PairFetch::request_for(
    const PairQuestion& question, Part part) const {
  const std::optional<view::MemberChoice> choice =
      part == Part::first ? std::optional{question.choice.first}
                          : question.choice.if_none;
  return choice.transform([this, &question](const view::MemberChoice& asked) {
    return request_with(asked, question.range, *saved_, clock_->now());
  });
}

void PairFetch::begin(const PairQuestion& question) {
  // Both, before the network: a session that has the second had asked for the
  // first.
  if (cache_ == providers::CacheUse::read and
      (give_saved(question, Part::first) or
       give_saved(question, Part::if_none))) {
    return;
  }
  start_->start(std::chrono::milliseconds{0});
  if (std::holds_alternative<StandsIn>(state_)) {
    Q_EMIT changed();
  } else {
    set(Loading{});
  }
}

bool PairFetch::give_saved(const PairQuestion& question, Part part) {
  const std::optional<view::RequestState> request = request_for(question, part);
  auto known = request ? in_session(*request, question.series.series, *saved_)
                       : std::nullopt;
  if (not known) {
    return false;
  }
  part_ = part;
  request_ = known->request;
  set(PairHere{.arrival = saved_arrival(std::move(known->answer),
                                        view::station_of(question.choice.first),
                                        known->request),
               .newer = {}});
  return true;
}

void PairFetch::fetch(const PairQuestion& question, Part part) {
  const std::optional<view::RequestState> request = request_for(question, part);
  if (not request) {
    set(HasNone{.series = question.series, .range = question.range});
    return;
  }
  part_ = part;
  request_ = *request;
  const core::Time now = clock_->now();
  fetch_.start(view::edited_request(request_, now), now, cache_, budget_);
}

void PairFetch::on_progress(const FetchProgress& progress) {
  std::visit(core::Overloaded{
                 [&](PairHere& here) {
                   here.newer = progress;
                   Q_EMIT progressed();
                 },
                 [&](StandsIn& other) {
                   other.progress = progress;
                   Q_EMIT progressed();
                 },
                 [&](Loading& loading) {
                   loading.progress = progress;
                   Q_EMIT progressed();
                 },
                 [&](const auto&) { set(Loading{.progress = progress}); }},
             state_);
}

void PairFetch::on_outcome(const FetchOutcome& outcome) {
  if (not question_) {
    return;
  }
  const PairQuestion& question = *question_;
  std::visit(
      core::Overloaded{
          [&](const Fetched& fetched) { on_fetched(question, fetched); },
          [&](const Failed& failed) {
            if (std::holds_alternative<fetch::NoData>(failed.failure.error)) {
              on_nothing(question);
            } else {
              end_without_data(failed);
            }
          },
          [&](const NotOffered& not_offered) {
            // The site itself says so, which the catalog did not know.
            if (std::holds_alternative<core::usgs::NotOffered>(
                    not_offered.problem)) {
              on_nothing(question);
            } else {
              end_without_data(not_offered);
            }
          },
          // A gauge's request is neither: a fault, and no wait without end.
          [this](const Idle&) { end_without_data(task_failed()); },
          [this](const InMemory&) { end_without_data(task_failed()); },
          [this](const auto& ended) { end_without_data(ended); }},
      outcome);
}

void PairFetch::on_fetched(const PairQuestion& question,
                           const Fetched& fetched) {
  if (const auto asked = view::question_of(request_)) {
    saved_->newer_came(*asked, question.range);
  }
  if (not has_value_of(fetched.shared(), wanted_of(question.series.series))) {
    on_nothing(question);
    return;
  }
  set(PairHere{.arrival = {.raw = fetched.shared(),
                           .station = view::station_of(question.choice.first),
                           .asked = request_.range,
                           .request = request_,
                           .requested = question.range,
                           .fetched = fetched.arrived()}});
}

void PairFetch::on_nothing(const PairQuestion& question) {
  if (std::holds_alternative<PairHere>(state_)) {
    end_without_data(
        Failed{.failure = {.error = fetch::NoData{}, .unit = std::nullopt}});
  } else if (part_ == Part::first) {
    fetch(question, Part::if_none);
  } else {
    set(HasNone{.series = question.series, .range = question.range});
  }
}

void PairFetch::end_without_data(Unanswered why) {
  auto* const here = std::get_if<PairHere>(&state_);
  if (here == nullptr) {
    set(std::visit([](auto& ended) { return PairState{std::move(ended)}; },
                   why));
    return;
  }
  here->newer = {};
  if (auto failure = why_not_refreshed(why)) {
    here->newer = *std::move(failure);
  }
  Q_EMIT progressed();
}

void PairFetch::set(PairState state) {
  drop_on_pool(std::exchange(state_, std::move(state)));
  Q_EMIT changed();
}

view::EditedRequest PairFetch::adopt(
    const core::StationId<core::provider::Usgs>& station,
    core::usgs::SiteSeries series, core::Time now) {
  const auto asked = asked_of_site(request_.station);
  request_.station =
      with_series(request_.station, station, std::move(series), now);
  // Its menu starts at another where it lacks the one asked for.
  if (asked and asked_of_site(request_.station) != asked) {
    return core::QueryProblem{core::usgs::NotOffered::parameter};
  }
  return view::edited_request(request_, now);
}

}  // namespace mov::app
