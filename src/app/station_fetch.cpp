// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/station_fetch.hpp"

#include <QFuture>
#include <QObject>
#include <QtCore/QtLogging>
#include <cstdint>
#include <expected>
#include <type_traits>
#include <utility>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/providers/take_finished.hpp"

namespace mov::app {

using UsgsId = core::StationId<core::provider::Usgs>;

/// While it lives, one of the object's signals or its sink runs.
class StationFetch::Notifying {
 public:
  explicit Notifying(StationFetch& fetch) noexcept : fetch_{&fetch} {
    ++fetch_->notifying_;
  }
  Notifying(const Notifying&) = delete;
  Notifying& operator=(const Notifying&) = delete;
  Notifying(Notifying&&) = delete;
  Notifying& operator=(Notifying&&) = delete;
  ~Notifying() { --fetch_->notifying_; }

 private:
  StationFetch* fetch_;
};

StationFetch::StationFetch(FetchProviders providers, AdoptSeries adopt,
                           const Clock& clock, TimerSource& timers,
                           QObject* parent)
    : QObject{parent},
      providers_{providers},
      adopt_{std::move(adopt)},
      clock_{&clock},
      stall_timer_{timers.make_timer([this] { on_stall(); })} {
  if (not adopt_) {
    qFatal("StationFetch: the AdoptSeries sink is empty");
  }
}

StationFetch::~StationFetch() {
  if (notifying_ > 0) {
    qFatal(
        "StationFetch: destroyed inside its own signal or sink; stop() it "
        "and deleteLater() it instead");
  }
  pending_.cancel();
}

void StationFetch::start(view::EditedRequest request, core::Time now) {
  stop();
  dispatch(std::move(request), now);
}

void StationFetch::stop() {
  pending_.cancel();
  stall_timer_->stop();
  loading_ = false;
  ++generation_.value;
}

void StationFetch::cancel() { stop_with(Cancelled{}); }

void StationFetch::stop_with(const FetchOutcome& result) {
  const FetchGeneration generation = generation_;
  stop();
  finish(generation, result);
}

void StationFetch::dispatch(view::EditedRequest request, core::Time now) {
  sent_ = SentRequest{.request = request, .now = now};
  // Data after the series is the second of two steps.
  const FetchStep step = loading_ ? FetchStep{.number = 2, .count = 2}
                                  : FetchStep{.number = 1, .count = 1};
  std::visit(
      core::Overloaded{
          [this](const view::NothingToFetch&) { finish(generation_, Idle{}); },
          [this](const view::InMemory& memory) {
            finish(generation_, InMemory{.station = memory.station});
          },
          [this](const view::CoopsUnlisted& station) {
            finish(generation_, Unlisted{.station = station});
          },
          [this](const core::QueryProblem& problem) {
            finish(generation_, NotOffered{.problem = problem});
          },
          [this](const view::SeriesFirst& first) {
            start_series(first.station);
          },
          [this, step](const core::ProviderRequest& provider_request) {
            start_data(provider_request, step);
          }},
      request);
}

bool StationFetch::begin_stage() {
  stall_timer_->start(stall_timeout);
  if (loading_) {
    return true;
  }
  loading_ = true;
  const FetchGeneration generation = generation_;
  {
    const Notifying notifying{*this};
    Q_EMIT started(generation);
  }
  return generation_ == generation;
}

void StationFetch::start_series(const UsgsId& station) {
  if (not begin_stage()) {
    return;
  }
  keep_stage(
      providers_.usgs.series(station), FetchStep{.number = 1, .count = 2},
      [this, station](providers::Result<core::usgs::SeriesSet> result) {
        on_series(std::move(result).transform(
            [&station](fetch::Fetched<core::usgs::SeriesSet> fetched) {
              return FetchedSiteSeries{
                  .station = station,
                  .series = core::usgs::SiteSeries{std::move(fetched.value)}};
            }));
      });
}

void StationFetch::on_series(
    std::expected<FetchedSiteSeries, fetch::Failure> fetched) {
  if (not fetched) {
    finish(generation_, Failed{.failure = std::move(fetched).error()});
    return;
  }
  const FetchGeneration generation = generation_;
  const core::Time now = clock_->now();
  view::EditedRequest request = [&] {
    const Notifying notifying{*this};
    return adopt_(fetched->station, std::move(fetched->series), now);
  }();
  if (generation_ != generation) {
    return;  // the sink stopped or restarted the fetch
  }
  if (std::holds_alternative<view::SeriesFirst>(request)) {
    // The sink did not adopt the series (SelectionFetch: unreachable, the
    // site is still the one selected). Asking again would loop.
    qWarning("StationFetch: the USGS series were not adopted");
    finish(generation_, Idle{});
    return;
  }
  dispatch(std::move(request), now);
}

void StationFetch::start_data(const core::ProviderRequest& request,
                              FetchStep step) {
  if (not begin_stage()) {
    return;
  }
  const auto fetch_from = [this, step](auto& provider,
                                       const auto& provider_request) {
    using Value = typename std::remove_reference_t<decltype(provider)>::Value;
    this->keep_stage(provider.fetch(provider_request), step,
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
void StationFetch::on_data(providers::Result<Value> result) {
  if (not result) {
    finish(generation_, Failed{.failure = std::move(result).error()});
    return;
  }
  finish(generation_, Fetched{RawSeries{*std::move(result)}});
}

template <class T, class F>
void StationFetch::keep_stage(providers::Head<T> head, FetchStep step,
                              F on_result) {
  const FetchGeneration generation = generation_;
  const std::uint64_t stage = ++stage_;
  providers::KeptChain chain = providers::keep(
      std::move(head), *this,
      [this, generation,
       on_result = std::move(on_result)](QFuture<T> future) mutable {
        T result = providers::take_finished(future);
        if (generation != generation_) {
          ++stale_dropped_;
          const Notifying notifying{*this};
          Q_EMIT staleDropped();
          return;
        }
        on_result(std::move(result));
      },
      [this, generation, step](fetch::Progress progress) {
        on_progress(generation, step, progress);
      });
  // A stage that ran inside keep() may have kept the next one already.
  if (stage_ == stage) {
    pending_ = std::move(chain);
  }
}

void StationFetch::on_progress(FetchGeneration generation, FetchStep step,
                               fetch::Progress progress) {
  if (generation != generation_ or not loading_) {
    return;  // a fetch that has ended: its timer stays stopped
  }
  stall_timer_->start(stall_timeout);
  const Notifying notifying{*this};
  Q_EMIT progressed(generation, step, progress);
}

void StationFetch::on_stall() {
  if (not loading_) {
    return;
  }
  stop_with(Stalled{});
}

void StationFetch::finish(FetchGeneration generation,
                          const FetchOutcome& result) {
  loading_ = false;
  stall_timer_->stop();
  const Notifying notifying{*this};
  Q_EMIT outcome(generation, result);
}

}  // namespace mov::app
