// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

// A provider's fetch through the session cache: what the providers' sources
// share (not part of the library's interface).

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <limits>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>

#include "mov/core/daily_series.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/total_size.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/io/part.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/detail/job.hpp"
#include "mov/providers/detail/result_cache.hpp"
#include "mov/providers/network.hpp"

namespace mov::providers::detail {

/// What a sample costs in the cache's estimate (§6.5): time, value, flags.
inline constexpr std::size_t bytes_per_sample = 24;
/// An entry's cost beyond its samples.
inline constexpr std::size_t bytes_per_entry = 1024;
/// The data of a range that ends this close to now are still arriving.
inline constexpr std::chrono::hours fresh_data{2};

[[nodiscard]] inline std::size_t samples(const core::TimeSeries& s) {
  return s.size();
}
[[nodiscard]] inline std::size_t samples(const core::DailySeries& s) {
  return s.size();
}
[[nodiscard]] inline std::size_t samples(const io::Part& part) {
  return core::total_size(part.columns() | std::views::values);
}
[[nodiscard]] inline std::size_t samples(const core::usgs::SeriesSet& set) {
  return set.size();
}
[[nodiscard]] inline std::size_t samples(const fetch::coops::Result& r) {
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

[[nodiscard]] inline std::size_t samples(const core::gauge::Answer& answer) {
  return std::ranges::fold_left(
      answer | std::views::values |
          std::views::transform([](const core::gauge::Answered& answered) {
            return answered.series.size();
          }),
      std::size_t{0}, std::plus{});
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

/// How long the answer of `host` to a request made now, for a range ending
/// at `end`, may be given again.
[[nodiscard]] inline CacheTerm term_of(fetch::Host host, core::Time end,
                                       const Network& network) {
  return {.settled = end + fresh_data <= NetworkAccess::now(network),
          .update_interval = network.options().update_interval.value_or(
              host.row().update_interval)};
}

/// `request` over the range of `other`.
template <class R>
  requires requires(R r) { r.range = r.range; }
[[nodiscard]] R over_range_of(R request, const R& other) {
  request.range = other.range;
  return request;
}
template <core::PlainGauge P>
[[nodiscard]] core::gauge::Request<P> over_range_of(
    core::gauge::Request<P> request, const core::gauge::Request<P>& other) {
  return std::move(request).over(other.range());
}
[[nodiscard]] inline core::usgs::Request over_range_of(
    const core::usgs::Request& request, const core::usgs::Request& other) {
  return std::visit(
      core::Overloaded{
          [](core::usgs::Continuous a,
             const core::usgs::Continuous& b) -> core::usgs::Request {
            a.range = b.range;
            return a;
          },
          [](core::usgs::Daily a,
             const core::usgs::Daily& b) -> core::usgs::Request {
            a.days = b.days;
            return a;
          },
          [](const auto& a, const auto& /*b*/) -> core::usgs::Request {
            return a;
          }},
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
                                             Project project, CacheTerm term) {
  using V = typename Plan::Value;
  assert_on_network_thread(network);
  if (auto hit = NetworkAccess::cache(network).find<Key, V>(
          key, options.cache, NetworkAccess::now(network))) {
    return from_cache<V, Out>(network, *std::move(hit), std::move(project));
  }
  typename Job<Plan, Out>::Store store = std::nullopt;
  if (term.worth_keeping() and NetworkAccess::cache(network).enabled()) {
    // The bound is read here, on the Network's thread: fits runs on the
    // pool and touches nothing shared.
    store = CacheStore<V>{
        .fits = [max = NetworkAccess::cache(network).max_bytes()](
                    const V& value) { return cache_cost(value) <= max; },
        .insert =
            [&network, key = std::move(key), term](Cached<V> cached) {
              const std::size_t bytes = cache_cost(*cached.value);
              NetworkAccess::cache(network).insert<Key, V>(
                  key, std::move(cached), bytes, term,
                  NetworkAccess::now(network));
            }};
  }
  return start_job<Plan, Out>(network, std::move(request), options,
                              std::move(project), std::move(store), term);
}

/// A cached_fetch keyed by the request. One for the latest data, whose
/// answers can be given again until the service has newer, is keyed by its
/// span: its instants are others a minute later.
template <class Plan, class Out, class Key, class Project>
[[nodiscard]] Head<Result<Out>> fetch_as_asked(Network& network, Key key,
                                               typename Plan::Request request,
                                               const FetchOptions& options,
                                               Project project,
                                               CacheTerm term) {
  if (options.latest and not term.settled and term.worth_keeping()) {
    return cached_fetch<Plan, Out>(
        network,
        LatestKey<Key>{.request = std::move(key), .latest = *options.latest},
        std::move(request), options, std::move(project), term);
  }
  return cached_fetch<Plan, Out>(network, std::move(key), std::move(request),
                                 options, std::move(project), term);
}

}  // namespace mov::providers::detail
