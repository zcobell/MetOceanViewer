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
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/total_size.hpp"
#include "mov/fetch/origin.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/fetch/spec/ndbc.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/fetch/spec/usgs.hpp"
#include "mov/io/part.hpp"
#include "mov/io/wire/origin_table.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/detail/job.hpp"
#include "mov/providers/detail/result_cache.hpp"
#include "mov/providers/network.hpp"

namespace mov::providers {

namespace {

namespace cu = core::usgs;
using detail::NetworkAccess;

/// What a sample costs in the cache's estimate (§6.5): time, value, flags.
constexpr std::size_t bytes_per_sample = 24;
/// An entry's cost beyond its samples.
constexpr std::size_t bytes_per_entry = 1024;
/// The data of a range that ends this close to now are still arriving.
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

/// How long the answer of `origin` to a request made now, for a range ending
/// at `end`, may be given again.
[[nodiscard]] detail::CacheTerm term_of(fetch::Origin origin, core::Time end,
                                        const Network& network) {
  return {.settled = end + fresh_data <= NetworkAccess::now(network),
          .update_interval = network.options().update_interval.value_or(
              io::wire::row_of(origin).update_interval)};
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

/// `request` over the range of `other`.
template <class R>
  requires requires(R r) { r.range; }
[[nodiscard]] R over_range_of(R request, const R& other) {
  request.range = other.range;
  return request;
}
[[nodiscard]] cu::Request over_range_of(const cu::Request& request,
                                        const cu::Request& other) {
  return std::visit(
      core::Overloaded{
          [](cu::Continuous a, const cu::Continuous& b) -> cu::Request {
            a.range = b.range;
            return a;
          },
          [](cu::Daily a, const cu::Daily& b) -> cu::Request {
            a.days = b.days;
            return a;
          },
          [](const auto& a, const auto& /*b*/) -> cu::Request { return a; }},
      request, other);
}

/// The key of a request for the latest data: two are equal for one span,
/// whenever each was made.
template <class R>
struct LatestKey {
  R request;
  core::Latest latest;
  friend bool operator==(const LatestKey& a, const LatestKey& b) {
    return a.latest == b.latest and
           over_range_of(a.request, b.request) == b.request;
  }
};

/// A fetch through the session cache, keyed by `key`: a hit is the
/// consumer's own copy, made on the pool and handed over on the Network's
/// thread; a miss, or a fetch that is to renew it, runs a job of `Plan`,
/// whose complete result is cached for `term` (the job copies it on the pool,
/// in its merge task). A result younger than the service's update interval
/// answers a renewing fetch too: there is nothing newer to ask for.
template <class Plan, class Out, class Key, class Project>
[[nodiscard]] Head<Result<Out>> cached_fetch(Network& network, Key key,
                                             typename Plan::Request request,
                                             const FetchOptions& options,
                                             Project project,
                                             detail::CacheTerm term) {
  using V = typename Plan::Value;
  detail::assert_on_network_thread(network);
  if (auto hit = NetworkAccess::cache(network).find<Key, V>(
          key, options.cache, NetworkAccess::now(network))) {
    return detail::from_cache<V, Out>(network, *std::move(hit),
                                      std::move(project));
  }
  typename detail::Job<Plan, Out>::Store store = std::nullopt;
  if (term.worth_keeping() and NetworkAccess::cache(network).enabled()) {
    // The bound is read here, on the Network's thread: fits runs on the
    // pool and touches nothing shared.
    store = detail::CacheStore<V>{
        .fits = [max = NetworkAccess::cache(network).max_bytes()](
                    const V& value) { return cache_cost(value) <= max; },
        .insert =
            [&network, key = std::move(key), term](detail::Cached<V> cached) {
              const std::size_t bytes = cache_cost(*cached.value);
              NetworkAccess::cache(network).insert<Key, V>(
                  key, std::move(cached), bytes, term,
                  NetworkAccess::now(network));
            }};
  }
  return detail::start_job<Plan, Out>(network, std::move(request), options,
                                      std::move(project), std::move(store));
}

/// A cached_fetch keyed by the request. One for the latest data, whose
/// answers can be given again until the service has newer, is keyed by its
/// span: its instants are others a minute later.
template <class Plan, class Out, class Key, class Project>
[[nodiscard]] Head<Result<Out>> fetch_as_asked(Network& network, Key key,
                                               typename Plan::Request request,
                                               const FetchOptions& options,
                                               Project project,
                                               detail::CacheTerm term) {
  if (options.latest and not term.settled and term.worth_keeping()) {
    return cached_fetch<Plan, Out>(
        network,
        LatestKey<Key>{.request = std::move(key), .latest = *options.latest},
        std::move(request), options, std::move(project), term);
  }
  return cached_fetch<Plan, Out>(network, std::move(key), std::move(request),
                                 options, std::move(project), term);
}

}  // namespace

Head<Result<CoopsValue>> CoopsProvider::fetch(Request request,
                                              FetchOptions options) {
  using Plan = fetch::OneStage<fetch::coops::DataSpec>;
  const auto term =
      term_of(fetch::Origin::coops_data, request.range.end(), *network_);
  Request key = request;
  auto station = request.station;
  return fetch_as_asked<Plan, Value>(
      *network_, std::move(key), std::move(request), options,
      [station = std::move(station)](fetch::coops::Result&& v) {
        return Value{.station = station, .data = std::move(v)};
      },
      term);
}

Head<Result<UsgsValue>> UsgsProvider::fetch(Request request,
                                            FetchOptions options) {
  const auto term = term_of(fetch::Origin::usgs, end_of(request), *network_);
  const Request key = request;
  return std::visit(
      [&](auto& r) -> Head<Result<Value>> {
        using C = std::remove_cvref_t<decltype(r)>;
        using Spec = typename fetch::usgs::DataSpecOf<C>::type;
        using Plan = fetch::TwoStages<fetch::usgs::SeriesSpec<C>,
                                      fetch::usgs::Resolve, Spec>;
        auto station = r.station;
        return fetch_as_asked<Plan, Value>(
            *network_, key, std::move(r), options,
            [station = std::move(station)](typename Spec::Value&& v) {
              return Value{
                  .station = station,
                  .data = std::variant<core::TimeSeries, core::DailySeries>{
                      std::move(v)}};
            },
            term);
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
      [](cu::SeriesSet&& set) { return std::move(set); },
      detail::CacheTerm{.settled = true});
}

Head<Result<NdbcValue>> NdbcProvider::fetch(Request request,
                                            FetchOptions options) {
  using Plan = fetch::OneStage<fetch::ndbc::StdMetSpec>;
  const auto term =
      term_of(fetch::Origin::ndbc, request.range.end(), *network_);
  Request key = request;
  auto station = request.station;
  return fetch_as_asked<Plan, Value>(
      *network_, std::move(key), std::move(request), options,
      [station = std::move(station)](io::Part&& part) {
        return Value{.station = station, .data = std::move(part)};
      },
      term);
}

}  // namespace mov::providers
