// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The USGS query (mov/core/provider/query.hpp), its default and chosen
// series, the NDBC default column (query_defaults.hpp), and
// ProviderRequest.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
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
using usgs::SiteSeries;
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

SiteSeries site(std::vector<SeriesInfo> rows) {
  auto set = SeriesSet::make(std::move(rows));
  REQUIRE(set.has_value());
  return SiteSeries{std::move(set).value_or(SeriesSet{})};
}

core::StationId<provider::Usgs> station() {
  auto id = core::StationId<provider::Usgs>::make("USGS-07374000");
  REQUIRE(id.has_value());
  return *std::move(id);
}

const TimeRange fixed = *TimeRange::make(at_ms(0), at_ms(day_ms));
constexpr core::QueryRange one_day =
    Latest{.span = core::WindowSpan::of<1, std::chrono::days>()};

usgs::Query query(ByParameter series) {
  return {.range = Between{.range = fixed}, .series = std::move(series)};
}

std::expected<usgs::Request, usgs::RequestProblem> request(
    const SiteSeries& site, const usgs::Query& q) {
  return core::make_request(station(), site, q, at_ms(0));
}

usgs::Request continuous(ByParameter series) {
  return usgs::Continuous{
      .station = station(), .series = std::move(series), .range = fixed};
}

ByParameter by(std::string_view code) {
  return ByParameter{.parameter = parameter(code)};
}

/// Whether make_request takes a C as the site's series.
template <class C>
constexpr bool takes_as_site = requires(const C& c, const usgs::Query& q) {
  core::make_request(std::declval<const core::StationId<provider::Usgs>&>(), c,
                     q, core::Time{});
};

}  // namespace

TEST_CASE("the site's series are their own type", "[core][query][usgs]") {
  // The catalog's capabilities hold only the map's series: make_request
  // does not take them.
  STATIC_REQUIRE(takes_as_site<SiteSeries>);
  STATIC_REQUIRE_FALSE(takes_as_site<UsgsCaps>);
  STATIC_REQUIRE_FALSE(takes_as_site<SeriesSet>);
  STATIC_REQUIRE_FALSE(std::is_convertible_v<SeriesSet, SiteSeries>);
  STATIC_REQUIRE_FALSE(std::is_constructible_v<SiteSeries, UsgsCaps>);
  const SiteSeries river = site({row('a', "00060")});
  CHECK(river.series().size() == 1);
  CHECK(river.capabilities().series == river.series());
  CHECK(river == site({row('a', "00060")}));
  CHECK_FALSE(river == site({row('b', "00060")}));
}

TEST_CASE("the USGS default series follows the parameter order",
          "[core][query][usgs]") {
  // 62620 before 62619 before 00065 before 00060, whatever the site's order.
  CHECK(usgs::default_series(site({row('a', "00060"), row('b', "00065"),
                                   row('c', "62619"), row('d', "62620")})) ==
        by("62620"));
  CHECK(usgs::default_series(site({row('a', "00060"), row('b', "00065"),
                                   row('c', "62619")})) == by("62619"));
  CHECK(usgs::default_series(site({row('a', "00060"), row('b', "00065")})) ==
        by("00065"));
  CHECK(usgs::default_series(site({row('a', "00060")})) == by("00060"));
}

TEST_CASE("the USGS default series needs a continuous Primary series",
          "[core][query][usgs]") {
  // Only daily values of 00060, and water temperature: no default.
  CHECK_FALSE(usgs::default_series(site({row('a', "00060", StatisticId::mean()),
                                         row('b', "00010")}))
                  .has_value());
  CHECK_FALSE(usgs::default_series(SiteSeries{SeriesSet{}}).has_value());
  // A daily 62620 does not beat a continuous 00065.
  CHECK(usgs::default_series(site({row('a', "62620", StatisticId::mean()),
                                   row('b', "00065")})) == by("00065"));
}

TEST_CASE("the USGS default series takes map_default's sublocation",
          "[core][query][usgs]") {
  // Two gage-height sensors, no main one: the one map_default picks (the
  // later key when neither has a validity: key order breaks the tie).
  const SiteSeries lock =
      site({row('a', "00065", StatisticId::instantaneous(), sub("Headwater")),
            row('b', "00065", StatisticId::instantaneous(), sub("Tailwater"))});
  const std::optional<ByParameter> want =
      usgs::map_default(lock.series(), parameter("00065"),
                        StatisticId::instantaneous())
          .transform([](const usgs::SeriesKey& key) {
            return ByParameter{.parameter = key.parameter,
                               .sublocation = key.sublocation};
          });
  REQUIRE(want.has_value());
  CHECK(usgs::default_series(lock) == want);
  CHECK(usgs::choose_series(lock, parameter("00065")) == want);
  // The request names the sublocation, so the fetch is not ambiguous.
  if (want) {
    CHECK(request(lock, query(*want)) == continuous(*want));
  }
}

TEST_CASE("the chosen USGS series is the wanted one or the default",
          "[core][query][usgs]") {
  const SiteSeries river = site({row('a', "00060"), row('b', "00065"),
                                 row('c', "00010", StatisticId::mean())});
  // The site has it.
  CHECK(usgs::choose_series(river, parameter("00060")) == by("00060"));
  // Nothing wanted, or a parameter it lacks or has only daily values of.
  CHECK(usgs::choose_series(river, std::nullopt) == by("00065"));
  CHECK(usgs::choose_series(river, parameter("62620")) == by("00065"));
  CHECK(usgs::choose_series(river, parameter("00010")) == by("00065"));
  // A parameter outside the map's set, when the site has it.
  const SiteSeries temperature = site({row('c', "00010")});
  CHECK(usgs::choose_series(temperature, parameter("00010")) == by("00010"));
  // Nothing to ask.
  CHECK_FALSE(usgs::choose_series(temperature, std::nullopt).has_value());
  CHECK_FALSE(
      usgs::choose_series(site({row('a', "00060", StatisticId::mean())}),
                          parameter("00060"))
          .has_value());
}

TEST_CASE("the USGS default query", "[core][query][usgs]") {
  CHECK(usgs::default_query(site({row('a', "00060")}), one_day) ==
        usgs::Query{.range = one_day, .series = by("00060")});
  CHECK_FALSE(
      usgs::default_query(site({row('c', "00010")}), one_day).has_value());
}

TEST_CASE("a USGS query becomes a continuous request", "[core][query][usgs]") {
  const SiteSeries river = site({row('a', "00060"), row('b', "00065")});
  CHECK(request(river, query(by("00060"))) == continuous(by("00060")));
  // A latest range resolves at now.
  const auto latest = core::make_request(
      station(), river, usgs::Query{.range = one_day, .series = by("00065")},
      at_ms(day_ms + 90'000));
  REQUIRE(latest.has_value());
  CHECK(std::get<usgs::Continuous>(*latest).range ==
        *TimeRange::make(at_ms(60'000), at_ms(day_ms + 60'000)));
}

TEST_CASE("every USGS problem", "[core][query][usgs]") {
  using usgs::RequestProblem;
  const SiteSeries river = site({row('a', "00060"), row('b', "00065"),
                                 row('c', "00010", StatisticId::mean())});
  // parameter: a series the site does not have.
  CHECK(request(river, query(by("62620"))) ==
        std::unexpected{RequestProblem{NotOffered::parameter}});
  // statistic: the parameter in daily values only.
  CHECK(request(river, query(by("00010"))) ==
        std::unexpected{RequestProblem{NotOffered::statistic}});
  // series: a sublocation the site does not have.
  CHECK(request(river, query(ByParameter{.parameter = parameter("00065"),
                                         .sublocation = sub("Tailwater")})) ==
        std::unexpected{RequestProblem{NotOffered::series}});
  // The range first.
  CHECK(core::make_request(station(), river,
                           usgs::Query{.range = one_day, .series = by("62620")},
                           at_ms(INT64_MIN)) ==
        std::unexpected{RequestProblem{RangeOutOfBounds{}}});
}

TEST_CASE("the NDBC default column follows the column order",
          "[core][query][ndbc]") {
  using core::GenericQuantity;
  using core::Quantity;
  using core::QuantityId;
  const auto first = [](std::vector<QuantityId> available) {
    return core::ndbc::default_column([&available](Quantity q) {
      return std::ranges::contains(available, QuantityId{q});
    });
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
  const auto r = request(site({row('a', "00060")}), query(by("00060")));
  REQUIRE(r.has_value());
  const core::ProviderRequest any = *r;
  CHECK(std::holds_alternative<usgs::Request>(any));
  const std::expected<core::ProviderRequest, QueryProblem> widened =
      r.transform_error([](const usgs::RequestProblem& p) {
        return core::to_query_problem(p);
      });
  CHECK(widened.has_value());
  const auto refused = request(site({row('a', "00060")}), query(by("62620")));
  CHECK(refused.transform_error([](const usgs::RequestProblem& p) {
    return core::to_query_problem(p);
  }) == std::unexpected{QueryProblem{NotOffered::parameter}});
}
