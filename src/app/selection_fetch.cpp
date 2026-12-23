// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/selection_fetch.hpp"

#include <QObject>
#include <chrono>
#include <utility>

namespace mov::app {

using namespace std::chrono_literals;

SelectionFetch::SelectionFetch(const Selection& selection, Query& query,
                               FetchProviders providers, const Clock& clock,
                               TimerSource& timers, QObject* parent)
    : QObject{parent},
      query_{&query},
      clock_{&clock},
      station_{providers,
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
                   &SelectionFetch::outcome);
  QObject::connect(&station_, &StationFetch::staleDropped, this,
                   &SelectionFetch::staleDropped);
  QObject::connect(&selection, &Selection::changed, this,
                   &SelectionFetch::on_selection_changed);
  QObject::connect(&query, &Query::requestEdited, this,
                   &SelectionFetch::on_request_edited);
}

void SelectionFetch::cancel() {
  if (not station_.loading() and not restart_timer_->active()) {
    return;
  }
  restart_timer_->stop();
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

void SelectionFetch::retry() { restart(); }

void SelectionFetch::on_selection_changed() { schedule_restart(); }

void SelectionFetch::on_request_edited() {
  if (restart_timer_->active()) {
    return;  // the restart due this turn reads the query then
  }
  // A Latest range resolves at `now`: compare at the sent request's (§4.2).
  const auto& sent = station_.sent();
  if (sent and view::edited_request(query_->state().request, sent->now) ==
                   sent->request) {
    return;
  }
  schedule_restart();
}

void SelectionFetch::schedule_restart() {
  station_.stop();
  restart_timer_->start(0ms);
}

void SelectionFetch::restart() {
  restart_timer_->stop();
  const core::Time now = clock_->now();
  station_.start(view::edited_request(query_->state().request, now), now);
}

view::EditedRequest SelectionFetch::adopt(
    const core::StationId<core::provider::Usgs>& station,
    core::usgs::SiteSeries series, core::Time now) {
  // Emits neither requestEdited nor displayChanged (§4.1 ★).
  query_->adopt(station, std::move(series));
  return view::edited_request(query_->state().request, now);
}

}  // namespace mov::app
