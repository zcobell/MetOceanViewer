// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/fetch_plan.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <string>
#include <variant>

#include "mov/cli/network_command.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/fetch/estimate.hpp"

namespace mov::cli {

namespace {

constexpr std::uint64_t saturated = std::numeric_limits<std::uint64_t>::max();

}  // namespace

core::coops::Request request_for(
    const core::StationId<core::provider::Coops>& station,
    const CoopsFetch& fetch) {
  return core::coops::Request{.station = station,
                              .range = fetch.range,
                              .product = fetch.choice.product()};
}

core::usgs::Request request_for(
    const core::StationId<core::provider::Usgs>& station,
    const UsgsFetch& fetch) {
  return std::visit(
      core::Overloaded{
          [&](const UsgsContinuousQuery& q) -> core::usgs::Request {
            return core::usgs::Continuous{
                .station = station, .series = q.series, .range = q.range};
          },
          [&](const UsgsDailyQuery& q) -> core::usgs::Request {
            return core::usgs::Daily{
                .station = station, .series = q.series, .days = q.days};
          }},
      fetch.query);
}

core::ndbc::StdMet request_for(
    const core::StationId<core::provider::Ndbc>& station,
    const NdbcFetch& fetch) {
  return core::ndbc::StdMet{.station = station, .range = fetch.range};
}

std::expected<void, UsageError> check_memory(std::uint64_t per_station,
                                             std::size_t stations,
                                             std::uint64_t max_samples) {
  const std::uint64_t total = fetch::saturating_multiply(per_station, stations);
  if (total <= max_samples) {
    return {};
  }
  return std::unexpected{UsageError{
      .code = UsageErrc::too_many_samples,
      .subject = "--max-samples",
      .expected = std::format(
          "the plan holds about {} samples ({} station(s) of {}), over the "
          "bound of {}; ask for a shorter range or fewer stations, or raise "
          "--max-samples",
          total == saturated ? std::string{"more than 1.8e19"}
                             : std::to_string(total),
          stations, per_station, max_samples),
      .topic = HelpTopic::fetch}};
}

}  // namespace mov::cli
