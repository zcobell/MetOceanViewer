// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/fetch_plan.hpp"

#include <chrono>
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
#include "mov/core/time.hpp"
#include "mov/core/windows.hpp"

namespace mov::cli {

namespace {

namespace cc = core::coops;
using std::chrono::minutes;

constexpr std::uint64_t saturated = std::numeric_limits<std::uint64_t>::max();

std::uint64_t saturating_multiply(std::uint64_t a, std::uint64_t b) noexcept {
  if (a != 0 and b > saturated / a) {
    return saturated;
  }
  return a * b;
}

/// ceil(length of `range` / `cadence`), the samples of one column.
std::uint64_t samples_over(core::TimeRange range, minutes cadence) noexcept {
  // end > begin, so the unsigned difference is the length (no overflow).
  const auto length =
      static_cast<std::uint64_t>(range.end().time_since_epoch().count()) -
      static_cast<std::uint64_t>(range.begin().time_since_epoch().count());
  const auto step = static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(cadence).count());
  return ((length - 1) / step) + 1;
}

minutes cadence_of(cc::Observed series) noexcept {
  switch (series) {
    case cc::Observed::six_minute:
      return minutes{6};
    case cc::Observed::one_minute:
      return minutes{1};
    case cc::Observed::hourly:
      break;
  }
  return minutes{60};
}

minutes cadence_of(cc::PredictionInterval interval) noexcept {
  switch (interval) {
    case cc::PredictionInterval::one:
      return minutes{1};
    case cc::PredictionInterval::five:
      return minutes{5};
    case cc::PredictionInterval::six:
      return minutes{6};
    case cc::PredictionInterval::ten:
      return minutes{10};
    case cc::PredictionInterval::fifteen:
      return minutes{15};
    case cc::PredictionInterval::thirty:
      return minutes{30};
    case cc::PredictionInterval::sixty:
      break;
  }
  return minutes{60};
}

minutes cadence_of(cc::MetInterval interval) noexcept {
  return interval == cc::MetInterval::hourly ? minutes{60} : minutes{6};
}

/// The cadence of a product's finest column and how many columns it has.
struct Shape {
  minutes cadence;
  std::uint64_t columns;
};

Shape shape_of(const cc::Product& product) {
  return std::visit(
      core::Overloaded{
          [](const cc::WaterLevel& w) {
            return std::visit(
                core::Overloaded{
                    [](cc::ObservedLevel o) {
                      return Shape{.cadence = cadence_of(o.series),
                                   .columns = 1};
                    },
                    [](cc::PredictedLevel p) {
                      return Shape{.cadence = cadence_of(p.interval),
                                   .columns = 1};
                    },
                    [](cc::ObservedVsPredicted p) {
                      return Shape{.cadence = cadence_of(cc::observed(p.grid)),
                                   .columns = 2};
                    }},
                w.kind);
          },
          [](cc::Meteorological m) {
            return Shape{.cadence = cadence_of(m.interval.get()),
                         .columns = m.product == cc::Met::wind ? 3U : 1U};
          },
          [](cc::AirGap) {
            return Shape{.cadence = minutes{6}, .columns = 1};
          }},
      product);
}

constexpr std::uint64_t ndbc_columns = 14;
constexpr minutes ndbc_cadence{10};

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

std::uint64_t estimated_samples(const CoopsFetch& fetch) {
  const Shape shape = shape_of(fetch.choice.product());
  return saturating_multiply(samples_over(fetch.range, shape.cadence),
                             shape.columns);
}

std::uint64_t estimated_samples(const UsgsFetch& fetch) {
  return std::visit(core::Overloaded{[](const UsgsContinuousQuery& q) {
                                       return samples_over(q.range, minutes{1});
                                     },
                                     [](const UsgsDailyQuery& q) {
                                       return static_cast<std::uint64_t>(
                                           q.days.size().count());
                                     }},
                    fetch.query);
}

std::uint64_t estimated_samples(const NdbcFetch& fetch) {
  return saturating_multiply(samples_over(fetch.range, ndbc_cadence),
                             ndbc_columns);
}

std::expected<void, UsageError> check_memory(std::uint64_t per_station,
                                             std::size_t stations,
                                             std::uint64_t max_samples) {
  const std::uint64_t total = saturating_multiply(per_station, stations);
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
