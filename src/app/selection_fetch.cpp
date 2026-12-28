// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/selection_fetch.hpp"

#include <QObject>
#include <chrono>
#include <utility>
#include <variant>

#include "mov/app/saved_answers.hpp"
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
        if (const auto asked = view::question_of(query_->request());
            fetched_ and asked) {
          saved_->spend(*asked);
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
  QObject::connect(saved_, &SavedAnswers::replaced, this,
                   &SelectionFetch::schedule_restart);
}

void SelectionFetch::cancel() {
  if (not station_.loading() and not restart_timer_->active()) {
    return;
  }
  restart_timer_->stop();
  if (const auto asked = view::question_of(query_->request())) {
    saved_->put_back(*asked);
  }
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

void SelectionFetch::retry() {
  if (const auto asked = view::question_of(query_->request())) {
    saved_->set_aside(*asked);
  }
  restart();
}

bool SelectionFetch::has_saved() const {
  const auto asked = view::question_of(query_->request());
  return asked and saved_->is_aside(*asked);
}

void SelectionFetch::show_saved() {
  const auto asked = view::question_of(query_->request());
  if (asked and saved_->put_back(*asked)) {
    restart();
  }
}

void SelectionFetch::on_selection_changed() { schedule_restart(); }

void SelectionFetch::on_request_edited() {
  if (restart_timer_->active()) {
    return;  // the restart due this turn reads the query then
  }
  if (restored_ != nullptr) {
    const auto asked = view::question_of(query_->request());
    if (not asked or not view::same_question(*asked, restored_->asked)) {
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
    if (restored_->at.end() > restored_->fetched) {
      saved_->set_aside(restored_->asked);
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
  if (give_saved()) {
    return;
  }
  const core::Time now = clock_->now();
  station_.start(view::edited_request(query_->request(), now), now);
}

SharedAnswer SelectionFetch::saved_answer() {
  const auto asked = view::question_of(query_->request());
  SharedAnswer answer = asked ? saved_->find(*asked) : nullptr;
  const auto* const usgs =
      std::get_if<view::UsgsChoice>(&query_->request().station);
  if (answer == nullptr or usgs == nullptr or usgs->series) {
    return answer;
  }
  if (not answer->site) {
    return nullptr;  // its menu would wait for ever: ask the network
  }
  query_->adopt(core::StationId{usgs->station}, *answer->site);
  // A site without the series that was saved of it is asked of another one.
  const auto adopted = view::question_of(query_->request());
  return adopted and view::same_question(*adopted, answer->asked) ? answer
                                                                  : nullptr;
}

bool SelectionFetch::give_saved() {
  SharedAnswer answer = saved_answer();
  if (answer == nullptr) {
    return false;
  }
  station_.stop();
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
  if (give_saved()) {
    return view::NothingToFetch{};  // this fetch is stopped: nobody reads it
  }
  return view::edited_request(query_->request(), now);
}

}  // namespace mov::app
