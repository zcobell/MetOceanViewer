// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/selection_fetch.hpp"

#include <QObject>
#include <chrono>
#include <optional>
#include <tuple>
#include <utility>
#include <variant>

#include "mov/app/saved_answers.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"

namespace mov::app {

using namespace std::chrono_literals;

SelectionFetch::SelectionFetch(SelectionFetchSources sources,
                               FetchProviders providers, const Clock& clock,
                               TimerSource& timers, QObject* parent)
    : QObject{parent},
      query_{&sources.query},
      saved_{&sources.saved},
      clock_{&clock},
      station_{providers, fetch::Priority::interactive,
               [this](const core::StationId<core::provider::Usgs>& station,
                      core::usgs::SiteSeries series, core::Time now) {
                 return adopt(station, std::move(series), now);
               },
               clock, timers},
      restart_timer_{timers.make_timer([this] { restart(); })} {
  QObject::connect(&station_, &StationFetch::started, this,
                   &SelectionFetch::started);
  QObject::connect(&station_, &StationFetch::progressed, this,
                   &SelectionFetch::progressed);
  QObject::connect(
      &station_, &StationFetch::outcome, this,
      [this](FetchGeneration generation, const FetchOutcome& result) {
        fetched_ = std::holds_alternative<Fetched>(result);
        const auto& sent = station_.sent();
        // The question that was sent, whatever the query has become.
        if (fetched_ and asked_ and sent) {
          if (const auto at = core::range_at(asked_->range, sent->now)) {
            saved_->newer_came(*asked_, *at);
          }
        }
        const SelectionOutcome ended = std::visit(
            [](const auto& o) { return SelectionOutcome{o}; }, result);
        Q_EMIT outcome(generation, ended);
      });
  QObject::connect(&station_, &StationFetch::staleDropped, this,
                   &SelectionFetch::staleDropped);
  QObject::connect(&sources.selection, &Selection::changed, this,
                   &SelectionFetch::on_selection_changed);
  QObject::connect(query_, &Query::requestEdited, this,
                   &SelectionFetch::on_request_edited);
  QObject::connect(query_, &Query::fetchAsked, this,
                   &SelectionFetch::on_fetch_asked);
  // Another session: what is shown or on its way was the last one's.
  QObject::connect(saved_, &SavedAnswers::replaced, this, [this] {
    first_ = AskFirst::session;
    schedule_restart();
  });
}

void SelectionFetch::cancel() {
  if (not station_.loading() and not restart_timer_->active()) {
    return;
  }
  restart_timer_->stop();
  if (go_back_to_saved()) {
    return;
  }
  if (station_.loading()) {
    station_.cancel();
    return;
  }
  // A restart due, nothing loading yet: StationFetch has nothing to cancel.
  // End it Cancelled with the current generation, and move on as a stop
  // does, so the next fetch's generation is past this outcome's.
  const FetchGeneration generation = station_.generation();
  station_.stop();
  Q_EMIT outcome(generation, Cancelled{});
}

void SelectionFetch::retry() {
  first_ = AskFirst::network;
  restart();
}

bool SelectionFetch::has_saved() const {
  const std::optional<view::Question> asked = question();
  return asked and saved_->find(*asked) != nullptr;
}

void SelectionFetch::show_saved() {
  if (has_saved()) {
    restart_timer_->stop();
    std::ignore = go_back_to_saved();
  }
}

void SelectionFetch::on_selection_changed() {
  first_ = AskFirst::session;
  schedule_restart();
}

void SelectionFetch::on_request_edited() {
  const bool same_question = view::question_of(query_->request()) == asked_;
  if (not same_question) {
    first_ = AskFirst::session;
  }
  if (restart_timer_->active()) {
    return;  // the restart due this turn reads the query then
  }
  if (restored_ != nullptr) {
    if (not same_question) {
      schedule_restart();
    }
    return;
  }
  // A Latest range resolves at `now`: compare at the sent request's (§4.2).
  const auto& sent = station_.sent();
  if (sent and
      view::edited_request(query_->request(), sent->now) == sent->request) {
    return;
  }
  schedule_restart();
}

void SelectionFetch::on_fetch_asked() {
  if (restart_timer_->active() or station_.loading()) {
    return;  // on its way
  }
  if (restored_ != nullptr) {
    // As below: the range was over when the answer was fetched.
    const view::SavedAnswerParts& kept = restored_->parts();
    if (kept.range.at().end() > kept.fetched) {
      first_ = AskFirst::network;
      schedule_restart();
    }
    return;
  }
  const auto& sent = station_.sent();
  if (fetched_ and sent and not reached_past(sent->now)) {
    return;  // here
  }
  schedule_restart();
}

bool SelectionFetch::reached_past(core::Time now) const {
  const auto range = core::range_at(query_->request().range, now);
  return range and range->end() > now;
}

void SelectionFetch::schedule_restart() {
  fetched_ = false;
  restored_.reset();
  not_refreshed_ = false;
  station_.stop();
  restart_timer_->start(0ms);
}

void SelectionFetch::restart() {
  restart_timer_->stop();
  fetched_ = false;
  restored_.reset();
  not_refreshed_ = false;
  if (first_ == AskFirst::session and give_saved(false)) {
    return;
  }
  asked_ = view::question_of(query_->request());
  const core::Time now = clock_->now();
  station_.start(view::edited_request(query_->request(), now), now);
}

std::optional<view::Question> SelectionFetch::question() const {
  view::RequestState asked = query_->request();
  if (const auto* const site = saved_->series_for(asked.station)) {
    const auto today = std::chrono::floor<std::chrono::days>(clock_->now());
    asked.station =
        view::adopt_series(asked.station, site->station, site->site, today)
            .value_or(asked.station);
  }
  return view::question_of(asked);
}

void SelectionFetch::adopt_saved_series() {
  if (const auto* const site = saved_->series_for(query_->request().station)) {
    query_->adopt(core::StationId{site->station}, site->site);
  }
}

bool SelectionFetch::give_saved(bool in_vain) {
  adopt_saved_series();
  const auto asked = view::question_of(query_->request());
  SharedAnswer answer = asked ? saved_->find(*asked) : nullptr;
  if (answer == nullptr) {
    return false;
  }
  station_.stop();
  restart_timer_->stop();  // the series adopted above may have started it
  asked_ = asked;
  fetched_ = false;
  restored_ = answer;
  not_refreshed_ = in_vain;
  Q_EMIT outcome(station_.generation(), Restored{.answer = std::move(answer)});
  return true;
}

bool SelectionFetch::go_back_to_saved() {
  const bool in_vain =
      std::exchange(first_, AskFirst::session) == AskFirst::network;
  return give_saved(in_vain);
}

view::EditedRequest SelectionFetch::adopt(
    const core::StationId<core::provider::Usgs>& station,
    core::usgs::SiteSeries series, core::Time now) {
  // Emits nothing that comes back here (§4.1 ★).
  query_->adopt(station, std::move(series));
  // The session has no answer: with one it would have had the series, and none
  // would have been asked for.
  asked_ = view::question_of(query_->request());
  return view::edited_request(query_->request(), now);
}

}  // namespace mov::app
