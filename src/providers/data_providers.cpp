// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/data_providers.hpp"

#include <chrono>
#include <type_traits>
#include <utility>
#include <variant>

#include "cached_fetch.hpp"
#include "mov/core/daily_series.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/origin.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/fetch/spec/ndbc.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/fetch/spec/usgs.hpp"
#include "mov/io/part.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/detail/result_cache.hpp"
#include "mov/providers/network.hpp"

namespace mov::providers {

namespace {

namespace cu = core::usgs;
using detail::cached_fetch;
using detail::fetch_as_asked;
using detail::term_of;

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

}  // namespace

Head<Result<CoopsValue>> CoopsProvider::fetch(Request request,
                                              FetchOptions options) {
  using Plan = fetch::OneStage<fetch::coops::DataSpec>;
  const auto term = term_of(fetch::host_of(fetch::Origin::coops_data),
                            request.range.end(), *network_);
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
  const auto term =
      term_of(fetch::host_of(fetch::Origin::usgs), end_of(request), *network_);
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
  const auto term = term_of(fetch::host_of(fetch::Origin::ndbc),
                            request.range.end(), *network_);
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
