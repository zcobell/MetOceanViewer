// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/pair_fetch.hpp"

#include <QObject>
#include <QtCore/QtLogging>
#include <chrono>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

#include "mov/app/data_state.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/providers/chain.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

[[nodiscard]] bool same_choice(const std::optional<view::MemberChoice>& a,
                               const std::optional<view::MemberChoice>& b) {
  return a and b
             ? view::same_choice(view::saved_choice(*a), view::saved_choice(*b))
             : a.has_value() == b.has_value();
}

/// Whether both ask the same of the same gauge, whatever the time.
[[nodiscard]] bool same_series(const PairQuestion& a, const PairQuestion& b) {
  return a.wanted == b.wanted and
         same_choice(a.choice.first, b.choice.first) and
         same_choice(a.choice.if_none, b.choice.if_none);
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

}  // namespace

PairFetch::PairFetch(FetchProviders providers, SavedAnswers& saved,
                     const Clock& clock, TimerSource& timers, QObject* parent)
    : QObject{parent},
      saved_{&saved},
      clock_{&clock},
      fetch_{providers, fetch::Priority::interactive,
             [this](const core::StationId<core::provider::Usgs>& station,
                    core::usgs::SiteSeries series, core::Time now) {
               return adopt(station, std::move(series), now);
             },
             clock, timers} {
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
    fetch_.stop();
    set(NotAsked{});
    ask(std::move(question));
  });
}

PairFetch::~PairFetch() = default;

void PairFetch::ask(std::optional<PairQuestion> question) {
  const bool known =
      question and question_ and same_series(*question, *question_);
  const bool same_time = known and question->range == question_->range;
  const bool nothing = not question and not question_;
  question_ = std::move(question);
  if (same_time or nothing) {
    return;
  }
  fetch_.stop();
  if (not known) {
    drop_on_pool(std::exchange(state_, NotAsked{}));
  }
  if (question_) {
    begin(*question_);
  } else {
    Q_EMIT changed();
  }
}

void PairFetch::refresh() {
  if (not question_ or fetch_.loading()) {
    return;
  }
  fetch(*question_,
        std::holds_alternative<PairHere>(state_) ? part_ : Part::first,
        providers::CacheUse::renew);
}

void PairFetch::cancel() { fetch_.cancel(); }

std::optional<FetchProgress> PairFetch::progress() const {
  if (const auto* const loading = std::get_if<Loading>(&state_)) {
    return loading->progress;
  }
  const auto* const here = std::get_if<PairHere>(&state_);
  const auto* const newer =
      here != nullptr ? std::get_if<FetchProgress>(&here->newer) : nullptr;
  return newer != nullptr ? std::optional{*newer} : std::nullopt;
}

std::optional<view::RequestState> PairFetch::request_for(
    const PairQuestion& question, Part part) const {
  const std::optional<view::MemberChoice> choice =
      part == Part::first ? std::optional{question.choice.first}
                          : question.choice.if_none;
  return choice.transform([this, &question](const view::MemberChoice& asked) {
    const view::StationChoice station = view::station_choice(asked);
    const view::UsgsAnswer* const site = saved_->series_for(asked);
    return view::RequestState{
        .range = core::Between{.range = question.range},
        .station = site != nullptr
                       ? with_series(station, core::StationId{site->station},
                                     site->site, clock_->now())
                       : station};
  });
}

void PairFetch::begin(const PairQuestion& question) {
  // Both, before the network: a session that has the second had asked for the
  // first.
  if (not give_saved(question, Part::first) and
      not give_saved(question, Part::if_none)) {
    fetch(question, Part::first, providers::CacheUse::read);
  }
}

bool PairFetch::give_saved(const PairQuestion& question, Part part) {
  const std::optional<view::RequestState> request = request_for(question, part);
  if (not request) {
    return false;
  }
  const auto asked = view::question_of(*request);
  SharedAnswer answer = asked ? saved_->find(*asked) : nullptr;
  if (answer == nullptr or not has_series(answer, question.wanted)) {
    return false;
  }
  part_ = part;
  request_ = *request;
  set(PairHere{.arrival = saved_arrival(std::move(answer),
                                        view::station_of(question.choice.first),
                                        *request)});
  return true;
}

void PairFetch::fetch(const PairQuestion& question, Part part,
                      providers::CacheUse cache) {
  const std::optional<view::RequestState> request = request_for(question, part);
  if (not request) {
    set(HasNone{});
    return;
  }
  part_ = part;
  cache_ = cache;
  request_ = *request;
  const core::Time now = clock_->now();
  fetch_.start(view::edited_request(request_, now), now, cache);
}

void PairFetch::on_progress(const FetchProgress& progress) {
  if (auto* const here = std::get_if<PairHere>(&state_)) {
    here->newer = progress;
    Q_EMIT changed();
  } else {
    set(Loading{.progress = progress});
  }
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
          // A gauge's request is neither.
          [](const Idle&) {}, [](const InMemory&) {},
          [this](const auto& ended) { end_without_data(ended); }},
      outcome);
}

void PairFetch::on_fetched(const PairQuestion& question,
                           const Fetched& fetched) {
  if (const auto asked = view::question_of(request_)) {
    saved_->newer_came(*asked, question.range);
  }
  if (not has_series(fetched.shared(), question.wanted)) {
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

PairHere* PairFetch::here_already() {
  auto* const here = std::get_if<PairHere>(&state_);
  return here != nullptr and question_ and
                 here->arrival.requested == question_->range
             ? here
             : nullptr;
}

void PairFetch::on_nothing(const PairQuestion& question) {
  if (here_already() != nullptr) {
    end_without_data(
        Failed{.failure = {.error = fetch::NoData{}, .unit = std::nullopt}});
  } else if (part_ == Part::first) {
    fetch(question, Part::if_none, cache_);
  } else {
    set(HasNone{});
  }
}

void PairFetch::end_without_data(Unanswered why) {
  if (auto* const here = here_already()) {
    here->newer = {};
    // Of a Cancel the user knows.
    if (not std::holds_alternative<Cancelled>(why)) {
      here->newer = std::move(why);
    }
    Q_EMIT changed();
    return;
  }
  set(std::visit([](auto& ended) { return PairState{std::move(ended)}; }, why));
}

void PairFetch::set(PairState state) {
  drop_on_pool(std::exchange(state_, std::move(state)));
  Q_EMIT changed();
}

view::EditedRequest PairFetch::adopt(
    const core::StationId<core::provider::Usgs>& station,
    core::usgs::SiteSeries series, core::Time now) {
  request_.station =
      with_series(request_.station, station, std::move(series), now);
  return view::edited_request(request_, now);
}

}  // namespace mov::app
