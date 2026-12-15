// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// STATIC_REQUIRE checks for the query vocabulary
// (mov/core/provider/query.hpp): ranges at now, CO-OPS and NDBC requests
// and their problems, and the CO-OPS defaults (query_defaults.hpp).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <concepts>
#include <cstdint>
#include <expected>
#include <optional>
#include <type_traits>
#include <variant>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/windows.hpp"
#include "test_helpers.hpp"

namespace core = mov::core;
namespace coops = mov::core::coops;
namespace provider = mov::core::provider;

using coops::Datum;
using coops::Met;
using coops::Meteorological;
using coops::MetInterval;
using coops::NotOffered;
using coops::Observed;
using coops::ObservedLevel;
using coops::ObservedVsPredicted;
using coops::PairedGrid;
using coops::PredictedLevel;
using coops::PredictionInterval;
using coops::Predictions;
using coops::ProductChoice;
using core::Between;
using core::Latest;
using core::QueryProblem;
using core::RangeOutOfBounds;
using core::Time;
using core::TimeRange;
using core::WindowSpan;
using mov::test::at_ms;
using CoopsCaps = core::Capabilities<provider::Coops>;
using NdbcCaps = core::Capabilities<provider::Ndbc>;

namespace {

constexpr std::int64_t minute_ms = 60'000;
constexpr std::int64_t day_ms = 24 * 60 * minute_ms;

constexpr WindowSpan one_day = WindowSpan::of<1, std::chrono::days>();

/// 2026-12-15T12:34:56.789Z.
constexpr Time noonish = at_ms(1'797'338'096'789);

constexpr TimeRange range(std::int64_t begin_ms, std::int64_t end_ms) {
  return *TimeRange::make(at_ms(begin_ms), at_ms(end_ms));
}

constexpr core::StationId<provider::Coops> coops_station() {
  return *core::StationId<provider::Coops>::make("8735180");
}

/// A tidal gauge: 6-minute and hourly water level, harmonic predictions,
/// wind, and MLLW, MSL and NAVD88.
constexpr CoopsCaps gauge() {
  return {.observed = {Observed::six_minute, Observed::hourly},
          .met = {Met::wind},
          .predictions = Predictions::any_interval,
          .datums = std::nullopt,
          .datums_offered = {Datum::mllw, Datum::msl, Datum::navd88}};
}

/// A harmonic prediction station without a gauge, with no datums listed.
constexpr CoopsCaps prediction_only() {
  return {.observed = {},
          .met = {},
          .predictions = Predictions::any_interval,
          .datums = std::nullopt,
          .datums_offered = {}};
}

/// A Great Lakes gauge: water level against IGLD85 and STND, no
/// predictions.
constexpr CoopsCaps great_lakes() {
  return {.observed = {Observed::six_minute},
          .met = {Met::air_temperature},
          .predictions = Predictions::none,
          .datums = std::nullopt,
          .datums_offered = {Datum::igld85, Datum::stnd}};
}

constexpr CoopsCaps met_station(coops::MetSet met) {
  return {.observed = {},
          .met = met,
          .predictions = Predictions::none,
          .datums = std::nullopt,
          .datums_offered = {}};
}

constexpr CoopsCaps air_gap_station() {
  return {.observed = {},
          .met = {},
          .air_gap = true,
          .predictions = Predictions::none,
          .datums = std::nullopt,
          .datums_offered = {}};
}

constexpr coops::Query query(ProductChoice product, Datum datum) {
  return {.range = Latest{.span = one_day}, .product = product, .datum = datum};
}

constexpr std::expected<coops::Request, QueryProblem> request(
    const CoopsCaps& caps, const coops::Query& q) {
  return core::make_request(coops_station(), caps, q, noonish);
}

constexpr std::optional<QueryProblem> problem(const CoopsCaps& caps,
                                              const coops::Query& q) {
  const auto r = request(caps, q);
  if (r) {
    return std::nullopt;
  }
  return r.error();
}

constexpr ProductChoice paired6{
    ObservedVsPredicted{.grid = PairedGrid::six_minute}};
constexpr ProductChoice observed6{
    ObservedLevel{.series = Observed::six_minute}};
constexpr ProductChoice predicted6{
    PredictedLevel{.interval = PredictionInterval::six}};
constexpr ProductChoice wind6{
    Meteorological{.product = Met::wind, .interval = MetInterval::six_minute}};

}  // namespace

TEST_CASE("query types are values", "[core][query][constexpr]") {
  STATIC_REQUIRE(std::copyable<Latest>);
  STATIC_REQUIRE(std::equality_comparable<Latest>);
  STATIC_REQUIRE(std::equality_comparable<Between>);
  STATIC_REQUIRE(std::copyable<coops::Query>);
  STATIC_REQUIRE(std::equality_comparable<coops::Query>);
  STATIC_REQUIRE(std::copyable<core::usgs::Query>);
  STATIC_REQUIRE(std::equality_comparable<core::ndbc::Query>);
  // No range and no datum is a default: leaving one out does not compile.
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<core::QueryRange>);
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<coops::Query>);
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<core::usgs::Query>);
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<core::ndbc::Query>);
}

TEST_CASE("a latest range ends at now floored to the minute",
          "[core][query][constexpr]") {
  constexpr std::int64_t floored = 1'797'338'040'000;  // 12:34:00.000
  STATIC_REQUIRE(core::range_at(Latest{.span = one_day}, noonish) ==
                 range(floored - day_ms, floored));
  // On the minute, now is the end.
  STATIC_REQUIRE(core::range_at(Latest{.span = one_day}, at_ms(floored)) ==
                 range(floored - day_ms, floored));
  // Before the epoch, floored toward the past.
  STATIC_REQUIRE(core::range_at(Latest{.span = one_day}, at_ms(-1)) ==
                 range(-minute_ms - day_ms, -minute_ms));
  // A span shorter than the minute's remainder still ends at the floor.
  STATIC_REQUIRE(core::range_at(Latest{.span = WindowSpan::of<1>()}, noonish) ==
                 range(floored - 1, floored));
}

TEST_CASE("a fixed range ignores now", "[core][query][constexpr]") {
  constexpr TimeRange fixed = range(0, day_ms);
  STATIC_REQUIRE(core::range_at(Between{.range = fixed}, noonish) == fixed);
  STATIC_REQUIRE(core::range_at(Between{.range = fixed}, at_ms(INT64_MIN)) ==
                 fixed);
}

TEST_CASE("a latest range that leaves the time scale is a problem",
          "[core][query][constexpr]") {
  // The end beyond +-2^53 ms.
  STATIC_REQUIRE(core::range_at(Latest{.span = one_day},
                                at_ms(core::max_abs_time_ms + minute_ms)) ==
                 std::unexpected{RangeOutOfBounds{}});
  // The begin beyond it.
  STATIC_REQUIRE(core::range_at(Latest{.span = one_day},
                                at_ms(-core::max_abs_time_ms + minute_ms)) ==
                 std::unexpected{RangeOutOfBounds{}});
  // now floored below INT64_MIN.
  STATIC_REQUIRE(core::range_at(Latest{.span = one_day}, at_ms(INT64_MIN)) ==
                 std::unexpected{RangeOutOfBounds{}});
  // The problem reaches make_request.
  STATIC_REQUIRE(core::make_request(coops_station(), gauge(),
                                    query(paired6, Datum::mllw),
                                    at_ms(INT64_MIN)) ==
                 std::unexpected{QueryProblem{RangeOutOfBounds{}}});
}

TEST_CASE("a product choice at a datum is the product",
          "[core][query][constexpr]") {
  STATIC_REQUIRE(coops::product_of(observed6, Datum::navd88) ==
                 coops::Product{coops::WaterLevel{
                     .kind = ObservedLevel{.series = Observed::six_minute},
                     .datum = Datum::navd88}});
  STATIC_REQUIRE(
      coops::product_of(predicted6, Datum::mllw) ==
      coops::Product{coops::WaterLevel{
          .kind = PredictedLevel{.interval = PredictionInterval::six},
          .datum = Datum::mllw}});
  STATIC_REQUIRE(
      coops::product_of(paired6, Datum::msl) ==
      coops::Product{coops::WaterLevel{
          .kind = ObservedVsPredicted{.grid = PairedGrid::six_minute},
          .datum = Datum::msl}});
  // The datum means nothing to met and air gap.
  STATIC_REQUIRE(coops::product_of(wind6, Datum::mllw) ==
                 coops::Product{std::get<Meteorological>(wind6)});
  STATIC_REQUIRE(coops::product_of(coops::AirGap{}, Datum::stnd) ==
                 coops::Product{coops::AirGap{}});
}

TEST_CASE("a CO-OPS query becomes the request", "[core][query][constexpr]") {
  constexpr std::int64_t floored = 1'797'338'040'000;
  STATIC_REQUIRE(
      request(gauge(), query(paired6, Datum::mllw)) ==
      coops::Request{.station = coops_station(),
                     .range = range(floored - day_ms, floored),
                     .product = coops::product_of(paired6, Datum::mllw)});
  // A met product is offered whatever the datum.
  STATIC_REQUIRE(request(gauge(), query(wind6, Datum::igld85)).has_value());
  // STND is always offered.
  STATIC_REQUIRE(request(gauge(), query(observed6, Datum::stnd)).has_value());
}

TEST_CASE("every CO-OPS problem is the offered() reason",
          "[core][query][constexpr]") {
  // product: no water level at a met station; no such met sensor; no air gap.
  STATIC_REQUIRE(
      problem(met_station({Met::wind}), query(observed6, Datum::mllw)) ==
      QueryProblem{NotOffered::product});
  STATIC_REQUIRE(
      problem(gauge(), query(Meteorological{.product = Met::salinity,
                                            .interval = MetInterval::hourly},
                             Datum::mllw)) ==
      QueryProblem{NotOffered::product});
  STATIC_REQUIRE(problem(gauge(), query(coops::AirGap{}, Datum::mllw)) ==
                 QueryProblem{NotOffered::product});
  // interval: a series the gauge lacks.
  STATIC_REQUIRE(
      problem(gauge(), query(ObservedLevel{.series = Observed::one_minute},
                             Datum::mllw)) ==
      QueryProblem{NotOffered::interval});
  // predictions: a gauge without them, asked for the pair.
  STATIC_REQUIRE(problem(great_lakes(), query(paired6, Datum::igld85)) ==
                 QueryProblem{NotOffered::predictions});
  // datum: one the station does not list.
  STATIC_REQUIRE(problem(gauge(), query(paired6, Datum::igld85)) ==
                 QueryProblem{NotOffered::datum});
}

TEST_CASE("an NDBC query becomes standard met over its range",
          "[core][query][constexpr]") {
  constexpr auto ndbc_station = [] {
    return *core::StationId<provider::Ndbc>::make("42040");
  };
  constexpr TimeRange fixed = range(0, day_ms);
  STATIC_REQUIRE(core::make_request(ndbc_station(), NdbcCaps{},
                                    core::ndbc::Query{.range = Between{fixed}},
                                    noonish) ==
                 core::ndbc::StdMet{.station = ndbc_station(), .range = fixed});
  STATIC_REQUIRE(
      core::make_request(ndbc_station(), NdbcCaps{},
                         core::ndbc::Query{.range = Latest{.span = one_day}},
                         at_ms(INT64_MIN)) ==
      std::unexpected{QueryProblem{RangeOutOfBounds{}}});
}

TEST_CASE("the CO-OPS default datum is MLLW, else the first offered",
          "[core][query][constexpr]") {
  STATIC_REQUIRE(coops::default_datum(gauge()) == Datum::mllw);
  STATIC_REQUIRE(coops::default_datum(great_lakes()) == Datum::igld85);
  STATIC_REQUIRE(coops::default_datum(prediction_only()) == Datum::stnd);
  constexpr CoopsCaps no_mllw = [] {
    CoopsCaps caps = gauge();
    caps.datums_offered = {Datum::navd88, Datum::mhw, Datum::msl};
    return caps;
  }();
  STATIC_REQUIRE(coops::default_datum(no_mllw) == Datum::mhw);
  // Every default is offered: water level at it is never refused for the
  // datum.
  STATIC_REQUIRE(
      core::offered(great_lakes(), coops::product_of(observed6, Datum::igld85))
          .has_value());
}

TEST_CASE("the CO-OPS default product, by station type",
          "[core][query][constexpr]") {
  // A gauge: observed against predicted at 6 minutes.
  STATIC_REQUIRE(coops::default_product(gauge()) == paired6);
  // A gauge without predictions: observed alone.
  STATIC_REQUIRE(coops::default_product(great_lakes()) == observed6);
  // An hourly-only gauge with predictions: the hourly pair.
  constexpr CoopsCaps hourly = [] {
    CoopsCaps caps = gauge();
    caps.observed = {Observed::hourly};
    return caps;
  }();
  STATIC_REQUIRE(
      coops::default_product(hourly) ==
      ProductChoice{ObservedVsPredicted{.grid = PairedGrid::hourly}});
  // A prediction-only station: predictions at 6 minutes.
  STATIC_REQUIRE(coops::default_product(prediction_only()) == predicted6);
  // A met station: wind first, then pressure and the temperatures.
  STATIC_REQUIRE(
      coops::default_product(met_station({Met::wind, Met::humidity})) == wind6);
  STATIC_REQUIRE(
      coops::default_product(met_station({Met::humidity, Met::air_pressure})) ==
      ProductChoice{Meteorological{.product = Met::air_pressure,
                                   .interval = MetInterval::six_minute}});
  STATIC_REQUIRE(
      coops::default_product(met_station({Met::visibility})) ==
      ProductChoice{Meteorological{.product = Met::visibility,
                                   .interval = MetInterval::six_minute}});
  // An air-gap station.
  STATIC_REQUIRE(coops::default_product(air_gap_station()) ==
                 ProductChoice{coops::AirGap{}});
  // A subordinate station without sensors offers nothing.
  constexpr CoopsCaps subordinate = [] {
    CoopsCaps caps = prediction_only();
    caps.predictions = Predictions::hilo_only;
    return caps;
  }();
  STATIC_REQUIRE_FALSE(coops::default_product(subordinate).has_value());
}

TEST_CASE("the CO-OPS default product order covers every met product once",
          "[core][query][constexpr]") {
  STATIC_REQUIRE(std::ranges::all_of(coops::every_met, [](Met m) {
    return std::ranges::count_if(
               coops::default_product_order, [m](const ProductChoice& c) {
                 // Not get_if: GCC 14 with ASan cannot compare the address of
                 // a static object with null in a constant expression.
                 return std::holds_alternative<Meteorological>(c) and
                        std::get<Meteorological>(c).product == m;
               }) == 1;
  }));
  // Every default product with the default datum is a query make_request
  // accepts at a station that offers everything.
  constexpr CoopsCaps everything = [] {
    CoopsCaps caps = gauge();
    caps.observed = {Observed::six_minute, Observed::hourly,
                     Observed::one_minute};
    caps.met = {Met::air_temperature, Met::water_temperature, Met::wind,
                Met::air_pressure,    Met::humidity,          Met::conductivity,
                Met::salinity,        Met::visibility};
    caps.air_gap = true;
    return caps;
  }();
  STATIC_REQUIRE(std::ranges::all_of(
      coops::default_product_order, [&](const ProductChoice& c) {
        return request(everything, query(c, coops::default_datum(everything)))
            .has_value();
      }));
}
