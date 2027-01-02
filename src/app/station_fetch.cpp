// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/station_fetch.hpp"

#include <QFuture>
#include <QObject>
#include <QThread>
#include <QtCore/QtGlobal>
#include <QtCore/QtLogging>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/fetch/estimate.hpp"
#include "mov/providers/take_finished.hpp"

namespace mov::app {

namespace {

[[nodiscard]] FetchWait wait_of(fetch::Activity activity) {
  switch (activity) {
    case fetch::Activity::waiting:
      return FetchWait::others;
    case fetch::Activity::held:
      return FetchWait::server;
    case fetch::Activity::none:
    case fetch::Activity::active:
      break;
  }
  return FetchWait::none;
}

}  // namespace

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

template <class F>
decltype(auto) StationFetch::notify(F&& f) {
  const Notifying notifying{*this};
  return std::forward<F>(f)();
}

StationFetch::StationFetch(FetchProviders providers, fetch::Priority priority,
                           AdoptSeries adopt, const Clock& clock,
                           TimerSource& timers, QObject* parent)
    : QObject{parent},
      providers_{providers},
      priority_{priority},
      adopt_{std::move(adopt)},
      clock_{&clock},
      stall_{timers, stall_timeout, [this] { on_stall(); }},
      wait_timer_{timers.make_timer([this] { on_wait_told(); })} {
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

void StationFetch::start(view::EditedRequest request, core::Time now,
                         providers::CacheUse cache, RequestBudget* budget,
                         std::optional<core::Latest> latest) {
  Q_ASSERT(thread() == QThread::currentThread());
  stop();
  cache_ = cache;
  budget_ = budget;
  latest_ = latest;
  dispatch(std::move(request), now, FetchStep{.number = 1, .count = 1});
}

void StationFetch::stop() {
  Q_ASSERT(thread() == QThread::currentThread());
  pending_.cancel();
  end_stage();
  loading_ = false;
  ++generation_.value;
}

void StationFetch::cancel() {
  Q_ASSERT(thread() == QThread::currentThread());
  if (not loading_) {
    return;  // one outcome per generation: the last one has had its own
  }
  stop_with(Cancelled{});
}

void StationFetch::stop_with(const FetchOutcome& result) {
  const FetchGeneration generation = generation_;
  stop();
  finish(generation, result);
}

void StationFetch::dispatch(view::EditedRequest request, core::Time now,
                            FetchStep step) {
  sent_ = SentRequest{.request = request, .now = now};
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
            if (may_send(1)) {
              start_series(first.station);
            }
          },
          [this, step, now](const core::ProviderRequest& provider_request) {
            if (may_send(fetch::first_requests(provider_request, now))) {
              start_data(provider_request, step);
            }
          }},
      request);
}

bool StationFetch::may_send(std::size_t requests) {
  if (budget_ == nullptr or budget_->take(requests)) {
    return true;
  }
  finish(generation_, HeldBack{.requests = requests});
  return false;
}

void StationFetch::end_stage() {
  stall_.stop();
  wait_timer_->stop();
}

bool StationFetch::begin_stage(FetchStep step) {
  stall_.start();
  wait_timer_->stop();
  waits_for_ = FetchWait::none;
  told_ = FetchProgress{.step = step, .units = std::nullopt};
  if (loading_) {
    return true;
  }
  loading_ = true;
  const FetchGeneration generation = generation_;
  notify([&] { Q_EMIT started(generation); });
  return generation_ == generation;
}

void StationFetch::start_series(const UsgsId& station) {
  constexpr FetchStep first{.number = 1, .count = 2};
  if (not begin_stage(first)) {
    return;
  }
  keep_stage(
      providers::provider<providers::UsgsProvider>(providers_)
          .series(station, options()),
      first, [this, station](providers::Result<core::usgs::SeriesSet> result) {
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
  view::EditedRequest request = notify([&] {
    return adopt_(fetched->station, std::move(fetched->series), now);
  });
  if (generation_ != generation) {
    return;  // the sink stopped or restarted the fetch
  }
  if (std::holds_alternative<view::SeriesFirst>(request)) {
    // The sink broke its contract and did not adopt the series (an owner's
    // bug). Asking again would loop.
    qWarning("StationFetch: the USGS series of %s were not adopted",
             std::string{fetched->station.value()}.c_str());
    finish(generation_, Idle{});
    return;
  }
  // Data after the series is the second of two steps.
  dispatch(std::move(request), now, FetchStep{.number = 2, .count = 2});
}

void StationFetch::start_data(const core::ProviderRequest& request,
                              FetchStep step) {
  if (not begin_stage(step)) {
    return;
  }
  const auto fetch_from = [this, step](auto& provider,
                                       const auto& provider_request) {
    using Value = typename std::remove_reference_t<decltype(provider)>::Value;
    this->keep_stage(provider.fetch(provider_request, options()), step,
                     [this](providers::Result<Value> result) {
                       this->on_data<Value>(std::move(result));
                     });
  };
  // Each request goes to the one provider that serves its type.
  std::visit(
      [&](const auto& r) {
        fetch_from(providers::provider_for(providers_, r), r);
      },
      request);
}

template <class Value>
void StationFetch::on_data(providers::Result<Value> result) {
  if (not result) {
    finish(generation_, Failed{.failure = std::move(result).error()});
    return;
  }
  const core::Time arrived = result->cached_at.value_or(clock_->now());
  finish(generation_, Fetched{RawSeries{*std::move(result)}, arrived});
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
          // Reachable: a stop made from the progress told inside keep(),
          // before pending_ holds this chain (see stale_dropped()).
          ++stale_dropped_;
          notify([this] { Q_EMIT staleDropped(); });
          return;
        }
        on_result(std::move(result));
      },
      [this, generation, step](fetch::Progress progress) {
        on_progress(generation, step, progress);
      });
  // A stage that ran inside keep() may have kept the next one already
  // (its outcome slot started another fetch): then pending_ holds that
  // chain, the only handle that cancels it, and this finished one must not
  // replace it.
  if (stage_ == stage) {
    pending_ = std::move(chain);
  }
}

void StationFetch::on_progress(FetchGeneration generation, FetchStep step,
                               fetch::Progress progress) {
  // Unreachable while KeptChain holds its contract: a stage releases its
  // watch, cancel() too. Asserted in debug, still dropped in release.
  Q_ASSERT(generation == generation_ and loading_);
  if (generation != generation_ or not loading_) {
    return;  // a fetch that has ended: its timer stays stopped
  }
  stall_.hear(progress);
  waits_for_ = wait_of(progress.activity);
  FetchProgress next{.step = step, .units = progress.units};
  if (waits_for_ == FetchWait::none) {
    wait_timer_->stop();
  } else if (told_.wait != FetchWait::none) {
    next.wait = waits_for_;
  } else if (not wait_timer_->active()) {
    wait_timer_->start(wait_told_after);
  }
  tell(next);
}

void StationFetch::on_wait_told() {
  FetchProgress next = told_;
  next.wait = waits_for_;
  tell(next);
}

void StationFetch::tell(const FetchProgress& progress) {
  if (progress == told_) {
    return;
  }
  told_ = progress;
  notify([&] { Q_EMIT progressed(generation_, progress); });
}

providers::FetchOptions StationFetch::options() const {
  return providers::FetchOptions{
      .priority = priority_, .cache = cache_, .latest = latest_};
}

void StationFetch::on_stall() {
  // Unreachable: every path that ends loading stops the timer first.
  Q_ASSERT(loading_);
  if (not loading_) {
    return;
  }
  stop_with(Stalled{});
}

void StationFetch::finish(FetchGeneration generation,
                          const FetchOutcome& result) {
  loading_ = false;
  end_stage();
  notify([&] { Q_EMIT outcome(generation, result); });
}

}  // namespace mov::app
