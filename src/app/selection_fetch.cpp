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
      selection_{&sources.selection},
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
  QObject::connect(&station_, &StationFetch::outcome, this,
                   &SelectionFetch::on_outcome);
  QObject::connect(&station_, &StationFetch::staleDropped, this,
                   &SelectionFetch::staleDropped);
  QObject::connect(&sources.selection, &Selection::changed, this,
                   &SelectionFetch::on_selection_changed);
  QObject::connect(selection_, &Selection::chosen, this,
                   &SelectionFetch::lift_limit);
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
  first_ = AskFirst::session;
  if (give_saved()) {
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

void SelectionFetch::lift_limit() {
  if (const auto station = selection_->station()) {
    saved_->lift(*station);
  }
}

void SelectionFetch::ask_network() {
  lift_limit();
  first_ = AskFirst::network;
  restart();
}

void SelectionFetch::on_outcome(FetchGeneration generation,
                                const FetchOutcome& result) {
  fetched_ = std::holds_alternative<Fetched>(result);
  if (fetched_) {
    shown_ = asked_;
    // The question that was sent, whatever the query has become.
    const auto& sent = station_.sent();
    if (asked_ and sent) {
      if (const auto at = core::range_at(asked_->range, sent->now)) {
        saved_->newer_came(*asked_, *at);
      }
    }
  } else if (not asks_again() and first_ == AskFirst::network and
             give_saved()) {
    return;
  }
  Q_EMIT outcome(
      generation,
      std::visit([](const auto& o) { return SelectionOutcome{o}; }, result));
}

void SelectionFetch::on_selection_changed() {
  first_ = AskFirst::session;
  shown_.reset();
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
  lift_limit();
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
  station_.stop();
  restart_timer_->start(0ms);
}

void SelectionFetch::restart() {
  restart_timer_->stop();
  fetched_ = false;
  restored_.reset();
  if (first_ == AskFirst::session and give_saved()) {
    return;
  }
  asked_ = view::question_of(query_->request());
  if (not asks_again()) {
    shown_.reset();
  }
  const core::Time now = clock_->now();
  const view::RequestState& request = query_->request();
  const auto* const latest = std::get_if<core::Latest>(&request.range);
  station_.start(view::edited_request(request, now), now, cache_use(first_),
                 asked_ ? saved_->budget_for(*asked_) : nullptr,
                 latest != nullptr ? std::optional{*latest} : std::nullopt);
}

void SelectionFetch::adopt_saved_series() {
  if (const auto* const site = saved_->series_for(query_->request().station)) {
    query_->adopt(core::StationId{site->station}, site->site);
  }
}

bool SelectionFetch::give_saved() {
  adopt_saved_series();
  const auto asked = view::question_of(query_->request());
  SharedAnswer answer = asked ? saved_->find(*asked) : nullptr;
  if (answer == nullptr) {
    return false;
  }
  station_.stop();
  restart_timer_->stop();  // the series adopted above may have started it
  asked_ = asked;
  shown_ = asked;
  first_ = AskFirst::session;
  fetched_ = false;
  restored_ = answer;
  Q_EMIT outcome(station_.generation(), Restored{.answer = std::move(answer)});
  return true;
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
