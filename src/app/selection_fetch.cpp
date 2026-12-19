// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/selection_fetch.hpp"

#include <QFuture>
#include <QObject>
#include <QtCore/QtLogging>
#include <chrono>
#include <cstdint>
#include <expected>
#include <type_traits>
#include <utility>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/providers/take_finished.hpp"

namespace mov::app {

using namespace std::chrono_literals;
using UsgsId = core::StationId<core::provider::Usgs>;

SelectionFetch::SelectionFetch(const Selection& selection, Query& query,
                               FetchProviders providers, const Clock& clock,
                               TimerSource& timers, QObject* parent)
    : QObject{parent},
      query_{&query},
      providers_{providers},
      clock_{&clock},
      restart_timer_{timers.make_timer([this] { restart(); })},
      stall_timer_{timers.make_timer([this] { on_stall(); })} {
  QObject::connect(&selection, &Selection::changed, this,
                   &SelectionFetch::on_selection_changed);
  QObject::connect(&query, &Query::requestEdited, this,
                   &SelectionFetch::on_request_edited);
}

SelectionFetch::~SelectionFetch() { pending_.cancel(); }

void SelectionFetch::cancel() {
  if (not loading_) {
    return;
  }
  stop();
  finish(Cancelled{});
}

void SelectionFetch::retry() { restart(); }

void SelectionFetch::on_selection_changed() { schedule_restart(); }

void SelectionFetch::on_request_edited() {
  if (restart_timer_->active()) {
    return;  // the restart due this turn reads the query then
  }
  // A Latest range resolves at `now`: compare at the sent request's (§4.2).
  if (sent_ and view::edited_request(query_->state().request, sent_->now) ==
                    sent_->request) {
    return;
  }
  schedule_restart();
}

void SelectionFetch::schedule_restart() {
  stop();
  restart_timer_->start(0ms);
}

void SelectionFetch::stop() {
  pending_.cancel();
  stall_timer_->stop();
  loading_ = false;
  ++generation_.value;
}

void SelectionFetch::restart() {
  restart_timer_->stop();
  stop();
  const core::Time now = clock_->now();
  dispatch(view::edited_request(query_->state().request, now), now);
}

void SelectionFetch::dispatch(view::EditedRequest request, core::Time now) {
  sent_ = Sent{.request = request, .now = now};
  std::visit(
      core::Overloaded{[this](const view::NothingToFetch&) { finish(Idle{}); },
                       [this](const view::CoopsUnlisted& station) {
                         finish(Unlisted{.station = station});
                       },
                       [this](const core::QueryProblem& problem) {
                         finish(NotOffered{.problem = problem});
                       },
                       [this](const view::SeriesFirst& first) {
                         start_series(first.station);
                       },
                       [this](const core::ProviderRequest& provider_request) {
                         start_data(provider_request);
                       }},
      request);
}

bool SelectionFetch::begin_stage() {
  stall_timer_->start(stall_timeout);
  if (loading_) {
    return true;
  }
  loading_ = true;
  const FetchGeneration generation = generation_;
  Q_EMIT started(generation);
  return generation_ == generation;
}

void SelectionFetch::start_series(const UsgsId& station) {
  if (not begin_stage()) {
    return;
  }
  keep_stage(providers_.usgs.series(station),
             [this, station](providers::Result<core::usgs::SeriesSet> result) {
               on_series(std::move(result).transform(
                   [&station](fetch::Fetched<core::usgs::SeriesSet> fetched) {
                     return FetchedSiteSeries{.station = station,
                                              .series = core::usgs::SiteSeries{
                                                  std::move(fetched.value)}};
                   }));
             });
}

void SelectionFetch::on_series(
    std::expected<FetchedSiteSeries, fetch::Failure> fetched) {
  if (not fetched) {
    finish(Failed{.failure = std::move(fetched).error()});
    return;
  }
  // Emits neither requestEdited nor displayChanged (§4.1 ★).
  query_->adopt(fetched->station, std::move(fetched->series));
  const core::Time now = clock_->now();
  view::EditedRequest request =
      view::edited_request(query_->state().request, now);
  if (std::holds_alternative<view::SeriesFirst>(request)) {
    // Unreachable: this stage is the current generation's, so the site is
    // still the one selected and adopt took. Asking again would loop.
    qWarning("SelectionFetch: the USGS series were not adopted");
    finish(Idle{});
    return;
  }
  dispatch(std::move(request), now);
}

void SelectionFetch::start_data(const core::ProviderRequest& request) {
  if (not begin_stage()) {
    return;
  }
  const auto fetch_from = [this](auto& provider, const auto& provider_request) {
    using Value = typename std::remove_reference_t<decltype(provider)>::Value;
    this->keep_stage(provider.fetch(provider_request),
                     [this](providers::Result<Value> result) {
                       this->on_data<Value>(std::move(result));
                     });
  };
  std::visit(
      core::Overloaded{
          [&](const core::coops::Request& r) {
            fetch_from(providers_.coops, r);
          },
          [&](const core::usgs::Request& r) { fetch_from(providers_.usgs, r); },
          [&](const core::ndbc::StdMet& r) { fetch_from(providers_.ndbc, r); }},
      request);
}

template <class Value>
void SelectionFetch::on_data(providers::Result<Value> result) {
  if (not result) {
    finish(Failed{.failure = std::move(result).error()});
    return;
  }
  finish(Fetched{RawSeries{*std::move(result)}});
}

template <class T, class F>
void SelectionFetch::keep_stage(providers::Head<T> head, F on_result) {
  const FetchGeneration generation = generation_;
  const std::uint64_t stage = ++stage_;
  providers::KeptChain chain = providers::keep(
      std::move(head), *this,
      [this, generation,
       on_result = std::move(on_result)](QFuture<T> future) mutable {
        T result = providers::take_finished(future);
        if (generation != generation_) {
          ++stale_dropped_;
          Q_EMIT staleDropped();
          return;
        }
        on_result(std::move(result));
      },
      [this, generation](fetch::Progress progress) {
        on_progress(generation, progress);
      });
  // A stage that ran inside keep() may have kept the next one already.
  if (stage_ == stage) {
    pending_ = std::move(chain);
  }
}

void SelectionFetch::on_progress(FetchGeneration generation,
                                 fetch::Progress progress) {
  if (generation != generation_ or not loading_) {
    return;  // a fetch that has ended: its timer stays stopped
  }
  stall_timer_->start(stall_timeout);
  Q_EMIT progressed(generation, progress);
}

void SelectionFetch::on_stall() {
  if (not loading_) {
    return;
  }
  stop();
  finish(Stalled{});
}

void SelectionFetch::finish(const FetchOutcome& result) {
  loading_ = false;
  stall_timer_->stop();
  Q_EMIT outcome(generation_, result);
}

}  // namespace mov::app
