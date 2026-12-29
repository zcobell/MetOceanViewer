// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// STATIC_REQUIRE checks for the query vocabulary
// (mov/core/provider/query.hpp): ranges at now, CO-OPS and NDBC requests
// and their problems, and the CO-OPS defaults (query_defaults.hpp).

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <ranges>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/station_type.hpp"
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
using coops::RequestProblem;
using core::Between;
using core::Latest;
using core::QueryProblem;
using core::RangeOutOfBounds;
using core::Time;
using core::TimeRange;
using core::WindowSpan;
using mov::test::at_ms;
using CoopsCaps = core::Capabilities<provider::Coops>;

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

/// 9450623 Big Salt Lake on 2026-12-16: a prediction station without a
/// gauge whose datums.json lists STND, MHHW and MHW but not MSL (no table).
constexpr CoopsCaps big_salt_lake() {
  return {.observed = {},
          .met = {},
          .predictions = Predictions::any_interval,
          .datums = std::nullopt,
          .datums_offered = {Datum::stnd, Datum::mhhw, Datum::mhw}};
}

/// A prediction station without a gauge whose datums.json makes a table.
constexpr CoopsCaps prediction_only_with_table() {
  return {.observed = {},
          .met = {},
          .predictions = Predictions::any_interval,
          .datums = core::DatumTable{},
          .datums_offered = {Datum::stnd, Datum::mhw, Datum::msl, Datum::mllw}};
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

constexpr std::expected<coops::Request, RequestProblem> request(
    const CoopsCaps& caps, const coops::Query& q) {
  return core::make_request(coops_station(), caps, q, noonish);
}

constexpr std::optional<RequestProblem> problem(const CoopsCaps& caps,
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

/// Whether Q can be built without a product: it cannot when the product
/// has no default.
template <class Q>
constexpr bool builds_without_product = requires {
  Q{.range = core::QueryRange{Latest{.span = one_day}}, .datum = Datum::mllw};
};
template <class Q>
constexpr bool builds_with_product = requires {
  Q{.range = core::QueryRange{Latest{.span = one_day}},
    .product = ProductChoice{coops::AirGap{}},
    .datum = Datum::mllw};
};

/// The 24 kinds of CO-OPS station: with or without an observed series, a
/// met sensor and air gap, by each kind of predictions.
constexpr std::array every_prediction_kind{
    Predictions::none, Predictions::hilo_only, Predictions::any_interval};
constexpr CoopsCaps station_kind(int i) {
  return {
      .observed = (i & 1) != 0 ? coops::ObservedSet{Observed::six_minute}
                               : coops::ObservedSet{},
      .met = (i & 2) != 0 ? coops::MetSet{Met::humidity} : coops::MetSet{},
      .air_gap = (i & 4) != 0,
      .predictions = every_prediction_kind.at(static_cast<std::size_t>(i / 8)),
      .datums = std::nullopt,
      .datums_offered = {}};
}
constexpr auto station_kinds = std::views::iota(0, 24);

/// The station type a product is shown under.
constexpr core::StationType type_of(const ProductChoice& choice) {
  if (std::holds_alternative<ObservedLevel>(choice) or
      std::holds_alternative<ObservedVsPredicted>(choice)) {
    return core::StationType::coops_water_level;
  }
  if (std::holds_alternative<PredictedLevel>(choice)) {
    return core::StationType::coops_predictions;
  }
  if (std::holds_alternative<Meteorological>(choice)) {
    return core::StationType::coops_met;
  }
  return core::StationType::coops_air_gap;
}

/// Every product choice (a vector: a choice has no default, so an array
/// of them cannot be filled in place).
constexpr std::vector<ProductChoice> every_choice() {
  std::vector<ProductChoice> out;
  out.reserve(3 + 2 + 7 + (8 * 2) + 1);
  for (const Observed s : coops::every_observed) {
    out.emplace_back(ObservedLevel{.series = s});
  }
  for (const PairedGrid g : {PairedGrid::six_minute, PairedGrid::hourly}) {
    out.emplace_back(ObservedVsPredicted{.grid = g});
  }
  for (const PredictionInterval p :
       {PredictionInterval::one, PredictionInterval::five,
        PredictionInterval::six, PredictionInterval::ten,
        PredictionInterval::fifteen, PredictionInterval::thirty,
        PredictionInterval::sixty}) {
    out.emplace_back(PredictedLevel{.interval = p});
  }
  for (const Met m : coops::every_met) {
    for (const MetInterval i : {MetInterval::six_minute, MetInterval::hourly}) {
      out.emplace_back(Meteorological{.product = m, .interval = i});
    }
  }
  out.emplace_back(coops::AirGap{});
  return out;
}

/// Whether no two choices are one product at the datum.
constexpr bool one_to_one_at(Datum d) {
  const std::vector<ProductChoice> all = every_choice();
  for (std::size_t i = 0; i < all.size(); ++i) {
    for (std::size_t j = i + 1; j < all.size(); ++j) {
      if (coops::product_of(all[i], d) == coops::product_of(all[j], d)) {
        return false;
      }
    }
  }
  return true;
}
/// One constant evaluation per datum: all of them at once take Clang past
/// its constexpr step limit.
template <Datum D>
constexpr bool one_to_one_v = one_to_one_at(D);

/// Whether takes_datum holds exactly for the water-level choices.
constexpr bool takes_datum_of_every_choice() {
  return std::ranges::all_of(every_choice(), [](const ProductChoice& c) {
    const bool level = std::holds_alternative<coops::ObservedLevel>(c) or
                       std::holds_alternative<coops::PredictedLevel>(c) or
                       std::holds_alternative<coops::ObservedVsPredicted>(c);
    return coops::takes_datum(c) == level;
  });
}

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
                 std::unexpected{RequestProblem{RangeOutOfBounds{}}});
}

TEST_CASE("the edges of the time scale", "[core][query][constexpr]") {
  constexpr std::int64_t max = core::max_abs_time_ms;
  // A span no range can have.
  STATIC_REQUIRE(
      core::range_at(Latest{.span = WindowSpan::of<INT64_MAX>()}, at_ms(0)) ==
      std::unexpected{RangeOutOfBounds{}});
  // now at the end of the scale: the end is its minute.
  constexpr std::int64_t last_minute = max / minute_ms * minute_ms;
  STATIC_REQUIRE(core::range_at(Latest{.span = one_day}, at_ms(max)) ==
                 range(last_minute - day_ms, last_minute));
  // A begin exactly at the start of the scale, and one past it.
  STATIC_REQUIRE(core::range_at(Latest{.span = WindowSpan::of<max>()},
                                at_ms(0)) == range(-max, 0));
  STATIC_REQUIRE(
      core::range_at(Latest{.span = WindowSpan::of<max + 1>()}, at_ms(0)) ==
      std::unexpected{RangeOutOfBounds{}});
}

TEST_CASE("each make_request error widens to a QueryProblem",
          "[core][query][constexpr]") {
  STATIC_REQUIRE(core::to_query_problem(RangeOutOfBounds{}) ==
                 QueryProblem{RangeOutOfBounds{}});
  STATIC_REQUIRE(core::to_query_problem(RequestProblem{RangeOutOfBounds{}}) ==
                 QueryProblem{RangeOutOfBounds{}});
  STATIC_REQUIRE(core::to_query_problem(RequestProblem{NotOffered::datum}) ==
                 QueryProblem{NotOffered::datum});
  STATIC_REQUIRE(core::to_query_problem(core::usgs::RequestProblem{
                     core::usgs::NotOffered::statistic}) ==
                 QueryProblem{core::usgs::NotOffered::statistic});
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
  // STND is offered at a gauge, listed or not.
  STATIC_REQUIRE(request(gauge(), query(observed6, Datum::stnd)).has_value());
}

TEST_CASE("every CO-OPS problem is the offered() reason",
          "[core][query][constexpr]") {
  // product: no water level at a met station; no such met sensor; no air gap.
  STATIC_REQUIRE(
      problem(met_station({Met::wind}), query(observed6, Datum::mllw)) ==
      RequestProblem{NotOffered::product});
  STATIC_REQUIRE(
      problem(gauge(), query(Meteorological{.product = Met::salinity,
                                            .interval = MetInterval::hourly},
                             Datum::mllw)) ==
      RequestProblem{NotOffered::product});
  STATIC_REQUIRE(problem(gauge(), query(coops::AirGap{}, Datum::mllw)) ==
                 RequestProblem{NotOffered::product});
  // interval: a series the gauge lacks.
  STATIC_REQUIRE(
      problem(gauge(), query(ObservedLevel{.series = Observed::one_minute},
                             Datum::mllw)) ==
      RequestProblem{NotOffered::interval});
  // predictions: a gauge without them, asked for the pair.
  STATIC_REQUIRE(problem(great_lakes(), query(paired6, Datum::igld85)) ==
                 RequestProblem{NotOffered::predictions});
  // datum: one the station does not list.
  STATIC_REQUIRE(problem(gauge(), query(paired6, Datum::igld85)) ==
                 RequestProblem{NotOffered::datum});
}

TEST_CASE("an NDBC query becomes standard met over its range",
          "[core][query][constexpr]") {
  constexpr auto ndbc_station = [] {
    return *core::StationId<provider::Ndbc>::make("42040");
  };
  constexpr TimeRange fixed = range(0, day_ms);
  STATIC_REQUIRE(core::make_request(ndbc_station(),
                                    core::ndbc::Query{.range = Between{fixed}},
                                    noonish) ==
                 core::ndbc::StdMet{.station = ndbc_station(), .range = fixed});
  STATIC_REQUIRE(core::make_request(
                     ndbc_station(),
                     core::ndbc::Query{.range = Latest{.span = one_day}},
                     at_ms(INT64_MIN)) == std::unexpected{RangeOutOfBounds{}});
}

TEST_CASE("the CO-OPS default datum is MSL, else the first offered",
          "[core][query][constexpr]") {
  STATIC_REQUIRE(coops::default_datum(gauge()) == Datum::msl);
  STATIC_REQUIRE(coops::default_datum(great_lakes()) == Datum::igld85);
  // A station without an observed series: MSL when it has no table.
  STATIC_REQUIRE(coops::default_datum(prediction_only()) == Datum::msl);
  STATIC_REQUIRE(coops::default_datum(big_salt_lake()) == Datum::msl);
  STATIC_REQUIRE(coops::default_datum(prediction_only_with_table()) ==
                 Datum::msl);
  // A gauge with no datum listed: STND.
  STATIC_REQUIRE(coops::default_datum(station_kind(1)) == Datum::stnd);
  constexpr auto gauge_at = [](coops::DatumSet offered) {
    CoopsCaps caps = gauge();
    caps.datums_offered = offered;
    return caps;
  };
  STATIC_REQUIRE(coops::default_datum(gauge_at(
                     {Datum::navd88, Datum::mhw, Datum::mllw})) == Datum::mllw);
  STATIC_REQUIRE(coops::default_datum(gauge_at({Datum::navd88, Datum::mhw})) ==
                 Datum::mhw);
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

TEST_CASE("every default product is a request at a full station",
          "[core][query][constexpr]") {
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

TEST_CASE("there is no default product", "[core][query][constexpr]") {
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<ProductChoice>);
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<coops::LevelKind>);
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<ObservedLevel>);
  STATIC_REQUIRE_FALSE(builds_without_product<coops::Query>);
  STATIC_REQUIRE(builds_with_product<coops::Query>);
}

TEST_CASE("the CO-OPS defaults agree with the station types",
          "[core][query][constexpr]") {
  // A station has a default product exactly when it has a type, and the
  // product is shown under one of its types.
  STATIC_REQUIRE(std::ranges::all_of(station_kinds, [](int i) {
    const CoopsCaps caps = station_kind(i);
    const core::TypeSet types = core::station_types(caps);
    const auto product = coops::default_product(caps);
    return product.has_value() == not types.empty() and
           (not product or types.contains(type_of(*product)));
  }));
  // A met station with harmonic predictions starts at its sensor.
  constexpr CoopsCaps met_with_predictions = [] {
    CoopsCaps caps = met_station({Met::humidity});
    caps.predictions = Predictions::any_interval;
    return caps;
  }();
  STATIC_REQUIRE(
      coops::default_product(met_with_predictions) ==
      ProductChoice{Meteorological{.product = Met::humidity,
                                   .interval = MetInterval::six_minute}});
  STATIC_REQUIRE(
      coops::default_product(station_kind(4 + 16)) ==  // air gap, predictions
      ProductChoice{coops::AirGap{}});
}

TEST_CASE("a product choice is one product at each datum",
          "[core][query][constexpr]") {
  STATIC_REQUIRE(every_choice().size() == 3 + 2 + 7 + (8 * 2) + 1);
  STATIC_REQUIRE([]<std::size_t... I>(std::index_sequence<I...>) {
    return (one_to_one_v<coops::every_datum[I]> and ...);
  }(std::make_index_sequence<coops::every_datum.size()>{}));
}

TEST_CASE("water-level choices take a datum, the others none",
          "[core][query][constexpr]") {
  STATIC_REQUIRE(takes_datum_of_every_choice());
}

TEST_CASE("the CO-OPS default query", "[core][query][constexpr]") {
  constexpr core::QueryRange latest = Latest{.span = one_day};
  STATIC_REQUIRE(
      coops::default_query(gauge(), latest) ==
      coops::Query{.range = latest, .product = paired6, .datum = Datum::msl});
  STATIC_REQUIRE(coops::default_query(great_lakes(), latest) ==
                 coops::Query{.range = latest,
                              .product = observed6,
                              .datum = Datum::igld85});
  STATIC_REQUIRE_FALSE(
      coops::default_query(station_kind(8), latest).has_value());  // hilo only
  // Prediction-only stations: predictions at a datum the station serves.
  STATIC_REQUIRE(coops::default_query(prediction_only(), latest) ==
                 coops::Query{.range = latest,
                              .product = predicted6,
                              .datum = Datum::msl});
  STATIC_REQUIRE(coops::default_query(big_salt_lake(), latest) ==
                 coops::Query{.range = latest,
                              .product = predicted6,
                              .datum = Datum::msl});
  STATIC_REQUIRE(coops::default_query(prediction_only_with_table(), latest) ==
                 coops::Query{.range = latest,
                              .product = predicted6,
                              .datum = Datum::msl});
  // A default query is a request.
  STATIC_REQUIRE(coops::default_query(gauge(), latest)
                     .transform([](const coops::Query& q) {
                       return request(gauge(), q).has_value();
                     }) == true);
}

TEST_CASE("the query of each provider", "[core][query][constexpr]") {
  STATIC_REQUIRE(std::same_as<core::Query<provider::Coops>, coops::Query>);
  STATIC_REQUIRE(std::same_as<core::Query<provider::Usgs>, core::usgs::Query>);
  STATIC_REQUIRE(std::same_as<core::Query<provider::Ndbc>, core::ndbc::Query>);
}

TEST_CASE("a range and the instants that it was", "[core][query][constexpr]") {
  using core::ResolvedRange;
  constexpr auto range_of = [](std::int64_t from, std::int64_t to) {
    return *core::TimeRange::make(core::Time{std::chrono::milliseconds{from}},
                                  core::Time{std::chrono::milliseconds{to}});
  };
  constexpr core::QueryRange fixed = core::Between{.range = range_of(5, 9)};
  constexpr core::QueryRange latest = Latest{.span = core::WindowSpan::of<4>()};
  constexpr std::unexpected other{core::OtherInstants{}};

  STATIC_REQUIRE(ResolvedRange::make(fixed, range_of(5, 9))->range() == fixed);
  STATIC_REQUIRE(ResolvedRange::make(fixed, range_of(5, 9))->at() ==
                 range_of(5, 9));
  STATIC_REQUIRE(ResolvedRange::make(fixed, range_of(6, 10)) == other);
  // Of the latest, only how long it was is known.
  STATIC_REQUIRE(ResolvedRange::make(latest, range_of(-2, 2)).has_value());
  STATIC_REQUIRE(ResolvedRange::make(latest, range_of(-2, 3)) == other);
  // Longer than a span can be.
  STATIC_REQUIRE(ResolvedRange::make(latest, *core::TimeRange::make(
                                                 core::Time::min(),
                                                 core::Time::max())) == other);
}
