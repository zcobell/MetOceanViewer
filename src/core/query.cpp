// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/provider/query.hpp"

#include <expected>
#include <optional>
#include <utility>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"

namespace mov::core {

namespace usgs {

namespace {

/// The parameter's continuous series at the sublocation map_default
/// chooses, when the site has a Primary instantaneous series of it.
std::optional<ByParameter> series_of(const SiteSeries& site,
                                     const ParameterCode& parameter) {
  return map_default(site.series(), parameter, StatisticId::instantaneous())
      .transform([&parameter](const SeriesKey& key) {
        return ByParameter{.parameter = parameter,
                           .sublocation = key.sublocation};
      });
}

}  // namespace

std::optional<ByParameter> default_series(const SiteSeries& site) {
  for (const ParameterCode& parameter : default_parameter_order) {
    if (auto series = series_of(site, parameter)) {
      return series;
    }
  }
  return std::nullopt;
}

std::optional<ByParameter> choose_series(
    const SiteSeries& site, const std::optional<ParameterCode>& wanted) {
  return wanted
      .and_then([&site](const ParameterCode& parameter) {
        return series_of(site, parameter);
      })
      .or_else([&site] { return default_series(site); });
}

std::optional<Query> default_query(const SiteSeries& site,
                                   const QueryRange& range) {
  return default_series(site).transform([&range](ByParameter series) {
    return Query{.range = range, .series = std::move(series)};
  });
}

}  // namespace usgs

std::expected<usgs::Request, usgs::RequestProblem> make_request(
    const StationId<provider::Usgs>& station, const usgs::SiteSeries& site,
    const usgs::Query& query, Time now) {
  const auto range = range_at(query.range, now);
  if (not range) {
    return std::unexpected{RangeOutOfBounds{}};
  }
  usgs::Request request = usgs::Continuous{
      .station = station, .series = query.series, .range = *range};
  if (const auto offer = offered(site.capabilities(), request); not offer) {
    return std::unexpected{offer.error()};
  }
  return request;
}

}  // namespace mov::core
