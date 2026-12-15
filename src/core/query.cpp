// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/provider/query.hpp"

#include <algorithm>
#include <expected>
#include <optional>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"

namespace mov::core {

namespace usgs {

std::optional<ByParameter> default_series(const SeriesSet& site) {
  for (const ParameterCode& parameter : default_parameter_order) {
    if (const auto key =
            map_default(site, parameter, StatisticId::instantaneous())) {
      return ByParameter{.parameter = parameter,
                         .sublocation = key->sublocation};
    }
  }
  return std::nullopt;
}

}  // namespace usgs

std::expected<usgs::Request, QueryProblem> make_request(
    const StationId<provider::Usgs>& station,
    const Capabilities<provider::Usgs>& caps, const usgs::Query& query,
    Time now) {
  const auto range = range_at(query.range, now);
  if (not range) {
    return std::unexpected{RangeOutOfBounds{}};
  }
  const std::optional<usgs::ByParameter> series =
      query.series ? query.series : usgs::default_series(caps.series);
  if (not series) {
    return std::unexpected{usgs::NotOffered::parameter};
  }
  usgs::Request request =
      usgs::Continuous{.station = station, .series = *series, .range = *range};
  if (const auto offer = offered(caps, request); not offer) {
    return std::unexpected{offer.error()};
  }
  return request;
}

}  // namespace mov::core
