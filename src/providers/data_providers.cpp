// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/data_providers.hpp"

#include <chrono>
#include <cstddef>
#include <limits>
#include <optional>
#include <ranges>
#include <type_traits>
#include <utility>
#include <variant>

#include "mov/core/daily_series.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/total_size.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/fetch/spec/ndbc.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/fetch/spec/usgs.hpp"
#include "mov/io/part.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/detail/job.hpp"
#include "mov/providers/detail/result_cache.hpp"

namespace mov::providers {

namespace {

namespace cu = core::usgs;
using detail::NetworkAccess;

/// What a sample costs in the cache's estimate (§6.5): time, value, flags.
constexpr std::size_t bytes_per_sample = 24;
/// An entry's cost beyond its samples.
constexpr std::size_t bytes_per_entry = 1024;
/// A request whose range ends this close to now is not cached: its data is
/// still arriving.
constexpr std::chrono::hours fresh_data{2};

[[nodiscard]] std::size_t samples(const core::TimeSeries& s) {
  return s.size();
}
[[nodiscard]] std::size_t samples(const core::DailySeries& s) {
  return s.size();
}
[[nodiscard]] std::size_t samples(const io::Part& part) {
  return core::total_size(part.columns() | std::views::values);
}
[[nodiscard]] std::size_t samples(const cu::SeriesSet& set) {
  return set.size();
}
[[nodiscard]] std::size_t samples(const fetch::coops::Result& r) {
  return std::visit(
      core::Overloaded{
          [](const core::TimeSeries& s) { return s.size(); },
          [](const core::ObsVsPred& p) {
            return p.observed.size() + p.predicted.size();
          },
          [](const fetch::coops::PartialPair& p) { return p.present.size(); },
          [](const fetch::coops::WindSeries& w) {
            return w.speed.size() + w.direction.size() + w.gust.size();
          }},
      r);
}

/// A value's estimated bytes in the cache, saturating.
template <class V>
[[nodiscard]] std::size_t cache_cost(const V& value) {
  constexpr std::size_t most = std::numeric_limits<std::size_t>::max();
  const std::size_t n = samples(value);
  if (n > (most - bytes_per_entry) / bytes_per_sample) {
    return most;
  }
  return bytes_per_entry + (n * bytes_per_sample);
}

/// Whether a range ending at `end` may be cached at `now`.
[[nodiscard]] bool settled(core::Time end, core::Time now) {
  return end + fresh_data <= now;
}

[[nodiscard]] core::Time end_of(const cu::Request& r) {
  return std::visit(
      core::Overloaded{[](const cu::Continuous& c) { return c.range.end(); },
                       [](const cu::Daily& d) {
                         // A local day ends at most 12 h after UTC
                         // midnight: UTC-12 is the westernmost offset in
                         // use.
                         constexpr std::chrono::hours westernmost_offset{12};
                         return core::Time{std::chrono::sys_days{
                                    d.days.end().time_since_epoch()}} +
                                westernmost_offset;
                       }},
      r);
}

/// A fetch through the session cache, keyed by `key`: a hit is the
/// consumer's own copy, made on the pool and handed over on the Network's
/// thread; a miss, or a fetch that is to renew it, runs a job of `Plan`,
/// whose complete result is cached when `cacheable` (the job copies it on
/// the pool, in its merge task).
template <class Plan, class Out, class Key, class Project>
[[nodiscard]] Head<Result<Out>> cached_fetch(Network& network, Key key,
                                             typename Plan::Request request,
                                             const FetchOptions& options,
                                             Project project, bool cacheable) {
  using V = typename Plan::Value;
  detail::assert_on_network_thread(network);
  if (options.cache == CacheUse::read) {
    if (auto hit = NetworkAccess::cache(network).find<Key, V>(key)) {
      return detail::from_cache<V, Out>(network, *std::move(hit),
                                        std::move(project));
    }
  }
  typename detail::Job<Plan, Out>::Store store = std::nullopt;
  if (cacheable and NetworkAccess::cache(network).enabled()) {
    // The bound is read here, on the Network's thread: fits runs on the
    // pool and touches nothing shared.
    store = detail::CacheStore<V>{
        .fits = [max = NetworkAccess::cache(network).max_bytes()](
                    const V& value) { return cache_cost(value) <= max; },
        .insert =
            [&network, key = std::move(key)](detail::Cached<V> cached) {
              const std::size_t bytes = cache_cost(*cached.value);
              NetworkAccess::cache(network).insert<Key, V>(
                  key, std::move(cached), bytes);
            }};
  }
  return detail::start_job<Plan, Out>(network, std::move(request), options,
                                      std::move(project), std::move(store));
}

}  // namespace

Head<Result<CoopsValue>> CoopsProvider::fetch(Request request,
                                              FetchOptions options) {
  using Plan = fetch::OneStage<fetch::coops::DataSpec>;
  const bool cacheable =
      settled(request.range.end(), NetworkAccess::now(*network_));
  Request key = request;
  auto station = request.station;
  return cached_fetch<Plan, Value>(
      *network_, std::move(key), std::move(request), options,
      [station = std::move(station)](fetch::coops::Result&& v) {
        return Value{.station = station, .data = std::move(v)};
      },
      cacheable);
}

Head<Result<UsgsValue>> UsgsProvider::fetch(Request request,
                                            FetchOptions options) {
  const bool cacheable =
      settled(end_of(request), NetworkAccess::now(*network_));
  const Request key = request;
  return std::visit(
      [&](auto& r) -> Head<Result<Value>> {
        using C = std::remove_cvref_t<decltype(r)>;
        using Spec = typename fetch::usgs::DataSpecOf<C>::type;
        using Plan = fetch::TwoStages<fetch::usgs::SeriesSpec<C>,
                                      fetch::usgs::Resolve, Spec>;
        auto station = r.station;
        return cached_fetch<Plan, Value>(
            *network_, key, std::move(r), options,
            [station = std::move(station)](typename Spec::Value&& v) {
              return Value{
                  .station = station,
                  .data = std::variant<core::TimeSeries, core::DailySeries>{
                      std::move(v)}};
            },
            cacheable);
      },
      request);
}

Head<Result<cu::SeriesSet>> UsgsProvider::series(
    const core::StationId<core::provider::Usgs>& station,
    FetchOptions options) {
  using Station = core::StationId<core::provider::Usgs>;
  using Plan = fetch::OneStage<fetch::usgs::SeriesSpec<Station>>;
  return cached_fetch<Plan, cu::SeriesSet>(
      *network_, station, station, options,
      [](cu::SeriesSet&& set) { return std::move(set); }, true);
}

Head<Result<NdbcValue>> NdbcProvider::fetch(Request request,
                                            FetchOptions options) {
  using Plan = fetch::OneStage<fetch::ndbc::StdMetSpec>;
  const bool cacheable =
      settled(request.range.end(), NetworkAccess::now(*network_));
  Request key = request;
  auto station = request.station;
  return cached_fetch<Plan, Value>(
      *network_, std::move(key), std::move(request), options,
      [station = std::move(station)](io::Part&& part) {
        return Value{.station = station, .data = std::move(part)};
      },
      cacheable);
}

}  // namespace mov::providers
