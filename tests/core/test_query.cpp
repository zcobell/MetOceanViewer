// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The USGS query (mov/core/provider/query.hpp) and its default series, the
// NDBC default column (query_defaults.hpp), and ProviderRequest.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/windows.hpp"
#include "test_helpers.hpp"

namespace core = mov::core;
namespace usgs = mov::core::usgs;
namespace provider = mov::core::provider;

using core::Between;
using core::Latest;
using core::QueryProblem;
using core::RangeOutOfBounds;
using core::TimeRange;
using mov::test::at_ms;
using usgs::ByParameter;
using usgs::NotOffered;
using usgs::ParameterCode;
using usgs::SeriesInfo;
using usgs::SeriesSet;
using usgs::StatisticId;
using UsgsCaps = core::Capabilities<provider::Usgs>;

namespace {

constexpr std::int64_t day_ms = 86'400'000;

ParameterCode parameter(std::string_view text) {
  const auto code = ParameterCode::make(text);
  REQUIRE(code.has_value());
  return *code;
}

usgs::Sublocation sub(std::string_view text) {
  auto s = usgs::Sublocation::make(std::string{text});
  REQUIRE(s.has_value());
  return *std::move(s);
}

/// A Primary series with id `id` (repeated to 32 hex digits).
SeriesInfo row(char id, std::string_view code,
               StatisticId stat = StatisticId::instantaneous(),
               std::optional<usgs::Sublocation> where = std::nullopt) {
  const auto series_id = usgs::TimeSeriesId::make(std::string(32, id));
  REQUIRE(series_id.has_value());
  return {.id = *series_id,
          .parameter = parameter(code),
          .statistic = stat,
          .parameter_name = "name of " + std::string{code},
          .primary = true,
          .unit = std::nullopt,
          .validity = core::ValidRange{},
          .sublocation = std::move(where)};
}

UsgsCaps site(std::vector<SeriesInfo> rows) {
  auto set = SeriesSet::make(std::move(rows));
  REQUIRE(set.has_value());
  return UsgsCaps{.series = std::move(set).value_or(SeriesSet{})};
}

core::StationId<provider::Usgs> station() {
  auto id = core::StationId<provider::Usgs>::make("USGS-07374000");
  REQUIRE(id.has_value());
  return *std::move(id);
}

const TimeRange fixed = *TimeRange::make(at_ms(0), at_ms(day_ms));

usgs::Query query(std::optional<ByParameter> series) {
  return {.range = Between{.range = fixed}, .series = std::move(series)};
}

std::expected<usgs::Request, QueryProblem> request(const UsgsCaps& caps,
                                                   const usgs::Query& q) {
  return core::make_request(station(), caps, q, at_ms(0));
}

usgs::Request continuous(ByParameter series) {
  return usgs::Continuous{
      .station = station(), .series = std::move(series), .range = fixed};
}

}  // namespace

TEST_CASE("the USGS default series follows the parameter order",
          "[core][query][usgs]") {
  // 62620 before 62619 before 00065 before 00060, whatever the site's order.
  CHECK(usgs::default_series(site({row('a', "00060"), row('b', "00065"),
                                   row('c', "62619"), row('d', "62620")})
                                 .series) ==
        ByParameter{.parameter = parameter("62620")});
  CHECK(usgs::default_series(
            site({row('a', "00060"), row('b', "00065"), row('c', "62619")})
                .series) == ByParameter{.parameter = parameter("62619")});
  CHECK(usgs::default_series(
            site({row('a', "00060"), row('b', "00065")}).series) ==
        ByParameter{.parameter = parameter("00065")});
  CHECK(usgs::default_series(site({row('a', "00060")}).series) ==
        ByParameter{.parameter = parameter("00060")});
}

TEST_CASE("the USGS default series needs a continuous Primary series",
          "[core][query][usgs]") {
  // Only daily values of 00060, and water temperature: no default.
  CHECK_FALSE(usgs::default_series(site({row('a', "00060", StatisticId::mean()),
                                         row('b', "00010")})
                                       .series)
                  .has_value());
  CHECK_FALSE(usgs::default_series(SeriesSet{}).has_value());
  // A daily 62620 does not beat a continuous 00065.
  CHECK(usgs::default_series(
            site({row('a', "62620", StatisticId::mean()), row('b', "00065")})
                .series) == ByParameter{.parameter = parameter("00065")});
}

TEST_CASE("the USGS default series takes map_default's sublocation",
          "[core][query][usgs]") {
  // Two gage-height sensors, no main one: the one map_default picks (the
  // later key when neither has a validity: key order breaks the tie).
  const UsgsCaps lock =
      site({row('a', "00065", StatisticId::instantaneous(), sub("Headwater")),
            row('b', "00065", StatisticId::instantaneous(), sub("Tailwater"))});
  const auto key = usgs::map_default(lock.series, parameter("00065"),
                                     StatisticId::instantaneous());
  REQUIRE(key.has_value());
  CHECK(usgs::default_series(lock.series) ==
        ByParameter{.parameter = parameter("00065"),
                    .sublocation = key->sublocation});
  // And make_request resolves without AmbiguousSeries at the fetch: the
  // request names the sublocation.
  const auto r = request(lock, query(std::nullopt));
  REQUIRE(r.has_value());
  CHECK(*r == continuous(ByParameter{.parameter = parameter("00065"),
                                     .sublocation = key->sublocation}));
}

TEST_CASE("a USGS query becomes a continuous request", "[core][query][usgs]") {
  const UsgsCaps river = site({row('a', "00060"), row('b', "00065")});
  // Without a series: the default one.
  CHECK(request(river, query(std::nullopt)) ==
        continuous(ByParameter{.parameter = parameter("00065")}));
  // With one: that one.
  CHECK(request(river, query(ByParameter{.parameter = parameter("00060")})) ==
        continuous(ByParameter{.parameter = parameter("00060")}));
  // A latest range resolves at now.
  const auto latest = core::make_request(
      station(), river,
      usgs::Query{
          .range = Latest{.span = core::WindowSpan::of<1, std::chrono::days>()},
          .series = std::nullopt},
      at_ms(day_ms + 90'000));
  REQUIRE(latest.has_value());
  CHECK(std::get<usgs::Continuous>(*latest).range ==
        *TimeRange::make(at_ms(60'000), at_ms(day_ms + 60'000)));
}

TEST_CASE("every USGS problem", "[core][query][usgs]") {
  const UsgsCaps river = site({row('a', "00060"), row('b', "00065"),
                               row('c', "00010", StatisticId::mean())});
  // parameter: a series the site does not have, and no default series.
  CHECK(request(river, query(ByParameter{.parameter = parameter("62620")})) ==
        std::unexpected{QueryProblem{NotOffered::parameter}});
  CHECK(request(site({row('c', "00010")}), query(std::nullopt)) ==
        std::unexpected{QueryProblem{NotOffered::parameter}});
  CHECK(request(UsgsCaps{}, query(std::nullopt)) ==
        std::unexpected{QueryProblem{NotOffered::parameter}});
  // statistic: the parameter in daily values only.
  CHECK(request(river, query(ByParameter{.parameter = parameter("00010")})) ==
        std::unexpected{QueryProblem{NotOffered::statistic}});
  // series: a sublocation the site does not have.
  CHECK(request(river, query(ByParameter{.parameter = parameter("00065"),
                                         .sublocation = sub("Tailwater")})) ==
        std::unexpected{QueryProblem{NotOffered::series}});
  // The range first.
  CHECK(
      core::make_request(
          station(), river,
          usgs::Query{
              .range =
                  Latest{.span = core::WindowSpan::of<1, std::chrono::days>()},
              .series = ByParameter{.parameter = parameter("62620")}},
          at_ms(INT64_MIN)) ==
      std::unexpected{QueryProblem{RangeOutOfBounds{}}});
}

TEST_CASE("the NDBC default column follows the column order",
          "[core][query][ndbc]") {
  using core::GenericQuantity;
  using core::Quantity;
  using core::QuantityId;
  const auto first = [](std::vector<QuantityId> available) {
    return core::ndbc::default_column(available);
  };
  CHECK(first({Quantity::water_temperature, Quantity::air_temperature,
               Quantity::air_pressure, Quantity::wave_height,
               Quantity::wind_speed}) == Quantity::wind_speed);
  CHECK(first({Quantity::water_temperature, Quantity::wave_height}) ==
        Quantity::wave_height);
  CHECK(first({Quantity::air_temperature, Quantity::air_pressure}) ==
        Quantity::air_pressure);
  CHECK(first({Quantity::water_temperature, Quantity::air_temperature}) ==
        Quantity::air_temperature);
  CHECK(first({Quantity::wind_direction, Quantity::water_temperature}) ==
        Quantity::water_temperature);
  // Nothing of the order: no default.
  CHECK_FALSE(
      first({Quantity::wind_direction, Quantity::dew_point, GenericQuantity{}})
          .has_value());
  CHECK_FALSE(first({}).has_value());
}

TEST_CASE("each request converts to a ProviderRequest", "[core][query]") {
  const UsgsCaps river = site({row('a', "00060")});
  const auto r = request(river, query(std::nullopt));
  REQUIRE(r.has_value());
  const core::ProviderRequest any = *r;
  CHECK(std::holds_alternative<usgs::Request>(any));
  const std::expected<core::ProviderRequest, QueryProblem> widened = r;
  CHECK(widened.has_value());
}
