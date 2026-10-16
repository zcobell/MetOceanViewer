// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/data_providers.hpp"

#include <QFuture>
#include <chrono>
#include <cstddef>
#include <utility>
#include <variant>
#include <vector>

#include "job.hpp"
#include "mov/core/daily_series.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/fetch/spec/ndbc.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/fetch/spec/usgs.hpp"
#include "result_cache.hpp"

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

[[nodiscard]] std::size_t samples(const std::vector<core::TimeSeries>& v) {
  std::size_t n = 0;
  for (const auto& s : v) {
    n += s.size();
  }
  return n;
}
[[nodiscard]] std::size_t samples(const fetch::coops::Result& r) {
  return std::visit(
      core::Overloaded{[](const core::TimeSeries& s) { return s.size(); },
                       [](const core::ObsVsPred& p) {
                         return p.observed.size() + p.predicted.size();
                       },
                       [](const fetch::coops::WindSeries& w) {
                         return w.speed.size() + w.direction.size() +
                                w.gust.size();
                       }},
      r);
}
[[nodiscard]] std::size_t samples(
    const std::variant<core::TimeSeries, core::DailySeries>& v) {
  return std::visit([](const auto& s) { return s.size(); }, v);
}

[[nodiscard]] std::size_t estimate(std::size_t n) {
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
                         // A local day ends at most 14 h after UTC midnight.
                         constexpr std::chrono::hours widest_offset{14};
                         return core::Time{std::chrono::sys_days{
                                    d.days.end().time_since_epoch()}} +
                                widest_offset;
                       }},
      r);
}

/// The ready future of a cached result: the consumer's own copy.
template <class V>
[[nodiscard]] QFuture<Result<V>> ready(const fetch::Fetched<V>& hit) {
  return QtFuture::makeReadyValueFuture(Result<V>{hit});
}

/// A finisher that caches a successful result whose range is settled.
template <class R, class V>
[[nodiscard]] auto caching(Network& network, R request, core::Time end) {
  return [&network, request = std::move(request), end](Result<V> r) {
    if (r and settled(end, NetworkAccess::now(network))) {
      NetworkAccess::cache(network).insert(request, *r,
                                           estimate(samples(r->value.data)));
    }
    return r;
  };
}

}  // namespace

QFuture<Result<CoopsValue>> CoopsProvider::fetch(Request request,
                                                 FetchOptions options) {
  if (auto hit =
          NetworkAccess::cache(*network_).find<Request, Value>(request)) {
    return ready(*hit);
  }
  using Plan = fetch::OneStage<fetch::coops::DataSpec>;
  auto cache = caching<Request, Value>(*network_, request, request.range.end());
  auto station = request.station;
  return detail::start_job<Plan, Value>(
      *network_, std::move(request), options,
      [cache = std::move(cache),
       station = std::move(station)](Result<fetch::coops::Result> r) {
        return cache(std::move(r).transform([&](auto fetched) {
          return detail::map_value(std::move(fetched), [&](auto v) {
            return Value{.station = station, .data = std::move(v)};
          });
        }));
      });
}

QFuture<Result<UsgsValue>> UsgsProvider::fetch(Request request,
                                               FetchOptions options) {
  if (auto hit =
          NetworkAccess::cache(*network_).find<Request, Value>(request)) {
    return ready(*hit);
  }
  auto cache = caching<Request, Value>(*network_, request, end_of(request));
  return std::visit(
      [&](auto& r) -> QFuture<Result<Value>> {
        using C = std::remove_cvref_t<decltype(r)>;
        using Spec = std::conditional_t<std::is_same_v<C, cu::Continuous>,
                                        fetch::usgs::ContinuousSpec,
                                        fetch::usgs::DailySpec>;
        using Plan = fetch::TwoStages<fetch::usgs::SeriesSpec<C>,
                                      fetch::usgs::Resolve, Spec>;
        auto station = r.station;
        return detail::start_job<Plan, Value>(
            *network_, std::move(r), options,
            [cache,
             station = std::move(station)](Result<typename Spec::Value> raw) {
              return cache(std::move(raw).transform([&](auto fetched) {
                return detail::map_value(std::move(fetched), [&](auto v) {
                  return Value{
                      .station = station,
                      .data = std::variant<core::TimeSeries, core::DailySeries>{
                          std::move(v)}};
                });
              }));
            });
      },
      request);
}

QFuture<Result<std::vector<core::usgs::SeriesInfo>>> UsgsProvider::series(
    const core::StationId<core::provider::Usgs>& station,
    FetchOptions options) {
  using Rows = std::vector<core::usgs::SeriesInfo>;
  using Station = core::StationId<core::provider::Usgs>;
  if (auto hit = NetworkAccess::cache(*network_).find<Station, Rows>(station)) {
    return ready(*hit);
  }
  using Plan = fetch::OneStage<fetch::usgs::SeriesSpec<Station>>;
  Network& network = *network_;
  return detail::start_job<Plan, Rows>(
      network, station, options, [&network, station](Result<Rows> r) {
        if (r) {
          NetworkAccess::cache(network).insert(station, *r,
                                               estimate(r->value.size()));
        }
        return r;
      });
}

QFuture<Result<NdbcValue>> NdbcProvider::fetch(Request request,
                                               FetchOptions options) {
  if (auto hit =
          NetworkAccess::cache(*network_).find<Request, Value>(request)) {
    return ready(*hit);
  }
  using Plan = fetch::OneStage<fetch::ndbc::StdMetSpec>;
  auto cache = caching<Request, Value>(*network_, request, request.range.end());
  auto station = request.station;
  return detail::start_job<Plan, Value>(
      *network_, std::move(request), options,
      [cache = std::move(cache),
       station = std::move(station)](Result<std::vector<core::TimeSeries>> r) {
        return cache(std::move(r).transform([&](auto fetched) {
          return detail::map_value(std::move(fetched), [&](auto v) {
            return Value{.station = station, .data = std::move(v)};
          });
        }));
      });
}

}  // namespace mov::providers
