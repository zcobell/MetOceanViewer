// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// STATIC_REQUIRE checks for offered() over CO-OPS capabilities
// (mov/core/provider/capabilities.hpp) and the NDBC vocabulary.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <concepts>
#include <expected>
#include <optional>
#include <type_traits>
#include <variant>

#include "mov/core/datum.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/station.hpp"

namespace coops = mov::core::coops;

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
using coops::Product;
using coops::WaterLevel;
using mov::core::offered;
using CoopsCaps = mov::core::Capabilities<mov::core::provider::Coops>;

namespace {

/// A tidal station: 6-minute and hourly water level, predictions, two met
/// sensors, three datums (and STND, which every station has).
constexpr CoopsCaps tidal() {
  return {.observed = {Observed::six_minute, Observed::hourly},
          .met = {Met::wind, Met::air_pressure},
          .predictions = Predictions::any_interval,
          .datums = mov::core::DatumTable{},
          .datums_offered = {Datum::mllw, Datum::msl, Datum::navd88}};
}

/// A Great Lakes station: water level against IGLD85, no predictions.
constexpr CoopsCaps great_lakes() {
  return {.observed = {Observed::six_minute, Observed::hourly,
                       Observed::one_minute},
          .met = {},
          .predictions = Predictions::none,
          .datums = std::nullopt,
          .datums_offered = {Datum::igld85}};
}

/// A met-only station.
constexpr CoopsCaps met_only() {
  return {.observed = {},
          .met = {Met::air_temperature},
          .predictions = Predictions::none,
          .datums = std::nullopt,
          .datums_offered = {}};
}

/// A met station that is a subordinate tide prediction station: high and
/// low waters only (e.g. 8578240 Piney Point on 2026-10-09).
constexpr CoopsCaps subordinate() {
  return {.observed = {},
          .met = {Met::wind},
          .predictions = Predictions::hilo_only,
          .datums = std::nullopt,
          .datums_offered = {Datum::mllw}};
}

/// 8764311 Eugene Island on 2026-12-16: harmonic predictions, no gauge,
/// `"datums": null`.
constexpr CoopsCaps eugene_island() {
  return {.observed = {},
          .met = {},
          .predictions = Predictions::any_interval,
          .datums = std::nullopt,
          .datums_offered = {}};
}

/// 9450623 Big Salt Lake on 2026-12-16: harmonic predictions, no gauge;
/// datums.json lists STND, MHHW and MHW but not MSL, so there is no table.
constexpr CoopsCaps big_salt_lake() {
  return {.observed = {},
          .met = {},
          .predictions = Predictions::any_interval,
          .datums = std::nullopt,
          .datums_offered = {Datum::stnd, Datum::mhhw, Datum::mhw}};
}

/// A prediction-only station whose datums.json makes a table (9452249 on
/// 2026-12-16 lists STND and the tidal datums).
constexpr CoopsCaps prediction_only_with_table() {
  return {
      .observed = {},
      .met = {},
      .predictions = Predictions::any_interval,
      .datums = mov::core::DatumTable{},
      .datums_offered = {Datum::stnd, Datum::mhhw, Datum::msl, Datum::mllw}};
}

constexpr Product level(coops::LevelKind kind, Datum d) {
  return WaterLevel{.kind = kind, .datum = d};
}
constexpr Product observed(Observed s, Datum d = Datum::mllw) {
  return level(ObservedLevel{.series = s}, d);
}
constexpr Product predicted(Datum d = Datum::mllw) {
  return level(PredictedLevel{.interval = PredictionInterval::six}, d);
}
constexpr Product paired(PairedGrid g, Datum d = Datum::mllw) {
  return level(ObservedVsPredicted{.grid = g}, d);
}
constexpr Product met(Met m) {
  return Meteorological{.product = m, .interval = MetInterval::hourly};
}

constexpr std::expected<void, NotOffered> refused(NotOffered why) {
  return std::unexpected{why};
}

constexpr bool is_offered(const CoopsCaps& caps, const Product& p) {
  return offered(caps, p).has_value();
}

}  // namespace

TEST_CASE("capabilities are values", "[core][capabilities][constexpr]") {
  STATIC_REQUIRE(std::regular<CoopsCaps>);
  STATIC_REQUIRE(std::is_nothrow_move_constructible_v<CoopsCaps>);
  using UsgsCaps = mov::core::Capabilities<mov::core::provider::Usgs>;
  using NdbcCaps = mov::core::Capabilities<mov::core::provider::Ndbc>;
  STATIC_REQUIRE(std::regular<UsgsCaps>);
  STATIC_REQUIRE(std::is_nothrow_move_constructible_v<UsgsCaps>);
  STATIC_REQUIRE(std::regular<NdbcCaps>);
  STATIC_REQUIRE(std::is_nothrow_move_constructible_v<NdbcCaps>);
  STATIC_REQUIRE(CoopsCaps{} == CoopsCaps{});
  STATIC_REQUIRE(tidal() != great_lakes());
}

TEST_CASE("NDBC vocabulary types are values", "[core][ndbc][constexpr]") {
  using mov::core::ndbc::FileKind;
  using mov::core::ndbc::StdMet;
  STATIC_REQUIRE(std::copyable<StdMet>);
  STATIC_REQUIRE(std::equality_comparable<StdMet>);
  STATIC_REQUIRE(std::is_nothrow_move_constructible_v<StdMet>);
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<StdMet>);
  STATIC_REQUIRE(mov::core::ndbc::grain.duration() == std::chrono::minutes{1});
}

TEST_CASE("NDBC files rank quality-controlled first",
          "[core][ndbc][constexpr]") {
  using mov::core::ndbc::FileKind;
  using mov::core::ndbc::precedence;
  STATIC_REQUIRE(precedence(FileKind::historical) == 0);
  STATIC_REQUIRE(precedence(FileKind::monthly) == 1);
  STATIC_REQUIRE(precedence(FileKind::monthly_latest) == 2);
  STATIC_REQUIRE(precedence(FileKind::realtime) == 3);
}

TEST_CASE("observed water level needs the series and the datum",
          "[core][capabilities][constexpr]") {
  STATIC_REQUIRE(is_offered(tidal(), observed(Observed::six_minute)));
  STATIC_REQUIRE(is_offered(tidal(), observed(Observed::hourly)));
  // Water level, but not at one minute.
  STATIC_REQUIRE(offered(tidal(), observed(Observed::one_minute)) ==
                 refused(NotOffered::interval));
  // No water level at all.
  STATIC_REQUIRE(offered(met_only(), observed(Observed::six_minute)) ==
                 refused(NotOffered::product));
  // A datum the station does not serve.
  STATIC_REQUIRE(offered(tidal(), observed(Observed::hourly, Datum::igld85)) ==
                 refused(NotOffered::datum));
  // Every station serves its station datum, listed or not.
  STATIC_REQUIRE(is_offered(tidal(), observed(Observed::hourly, Datum::stnd)));
  STATIC_REQUIRE(
      is_offered(great_lakes(), observed(Observed::one_minute, Datum::stnd)));
  STATIC_REQUIRE(
      is_offered(great_lakes(), observed(Observed::one_minute, Datum::igld85)));
  STATIC_REQUIRE(offered(great_lakes(), observed(Observed::one_minute)) ==
                 refused(NotOffered::datum));
  // The series is checked before the datum.
  STATIC_REQUIRE(offered(met_only(), observed(Observed::hourly, Datum::mhhw)) ==
                 refused(NotOffered::product));
}

TEST_CASE("predictions need the station's predictions and the datum",
          "[core][capabilities][constexpr]") {
  STATIC_REQUIRE(is_offered(tidal(), predicted()));
  STATIC_REQUIRE(is_offered(tidal(), predicted(Datum::navd88)));
  STATIC_REQUIRE(offered(tidal(), predicted(Datum::mhw)) ==
                 refused(NotOffered::datum));
  STATIC_REQUIRE(offered(great_lakes(), predicted(Datum::igld85)) ==
                 refused(NotOffered::predictions));
  // Predictions are checked before the datum.
  STATIC_REQUIRE(offered(great_lakes(), predicted(Datum::mllw)) ==
                 refused(NotOffered::predictions));
  STATIC_REQUIRE(is_offered(tidal(), predicted(Datum::stnd)));
}

TEST_CASE("a table without MSL is none that predictions are served on",
          "[core][capabilities][constexpr]") {
  constexpr auto with_zero_on_nhn = [] {
    constexpr std::array zero{mov::core::DatumHeight{
        .datum = mov::core::VerticalDatum::stnd, .height = {}}};
    CoopsCaps caps = prediction_only_with_table();
    caps.datums =
        mov::core::DatumTable::from_heights(mov::core::VerticalDatum::nhn, zero)
            .value();
    return caps;
  }();
  STATIC_REQUIRE(serves(with_zero_on_nhn, Datum::msl));
  STATIC_REQUIRE_FALSE(serves(with_zero_on_nhn, Datum::stnd));
}

TEST_CASE("a station without an observed series serves its table's datums",
          "[core][capabilities][constexpr]") {
  // With a table: exactly the listed datums, STND only when listed.
  STATIC_REQUIRE(is_offered(prediction_only_with_table(), predicted()));
  STATIC_REQUIRE(
      is_offered(prediction_only_with_table(), predicted(Datum::stnd)));
  STATIC_REQUIRE(
      is_offered(prediction_only_with_table(), predicted(Datum::msl)));
  STATIC_REQUIRE(
      offered(prediction_only_with_table(), predicted(Datum::navd88)) ==
      refused(NotOffered::datum));
  constexpr auto unlisted_stnd = [] {
    CoopsCaps caps = prediction_only_with_table();
    caps.datums_offered = {Datum::msl, Datum::mllw};
    return caps;
  };
  STATIC_REQUIRE(offered(unlisted_stnd(), predicted(Datum::stnd)) ==
                 refused(NotOffered::datum));
  // No table: MSL alone, whatever is listed.
  STATIC_REQUIRE(is_offered(eugene_island(), predicted(Datum::msl)));
  STATIC_REQUIRE(offered(eugene_island(), predicted(Datum::stnd)) ==
                 refused(NotOffered::datum));
  STATIC_REQUIRE(offered(eugene_island(), predicted(Datum::mllw)) ==
                 refused(NotOffered::datum));
  STATIC_REQUIRE(is_offered(big_salt_lake(), predicted(Datum::msl)));
  STATIC_REQUIRE(std::ranges::all_of(
      std::array{Datum::stnd, Datum::mhhw, Datum::mhw, Datum::mlw, Datum::mllw},
      [](Datum d) {
        return offered(big_salt_lake(), predicted(d)) ==
               refused(NotOffered::datum);
      }));
  // A met station with predictions follows the same rule.
  constexpr auto met_with_predictions = [] {
    CoopsCaps caps = met_only();
    caps.predictions = Predictions::any_interval;
    return caps;
  };
  STATIC_REQUIRE(is_offered(met_with_predictions(), predicted(Datum::msl)));
  STATIC_REQUIRE(offered(met_with_predictions(), predicted(Datum::stnd)) ==
                 refused(NotOffered::datum));
}

TEST_CASE("a subordinate station has no prediction interval v5.0 offers",
          "[core][capabilities][constexpr]") {
  // Subordinate stations serve only high and low waters (hilo, v5-extras
  // #7); every PredictionInterval is refused, as an interval.
  STATIC_REQUIRE(offered(subordinate(), predicted()) ==
                 refused(NotOffered::interval));
  STATIC_REQUIRE(offered(subordinate(), predicted(Datum::mhhw)) ==
                 refused(NotOffered::interval));
  STATIC_REQUIRE(offered(subordinate(), paired(PairedGrid::hourly)) ==
                 refused(NotOffered::product));
  STATIC_REQUIRE(is_offered(subordinate(), met(Met::wind)));
  constexpr auto with_water_level = [] {
    CoopsCaps caps = subordinate();
    caps.observed = {Observed::six_minute};
    return caps;
  };
  STATIC_REQUIRE(offered(with_water_level(), paired(PairedGrid::six_minute)) ==
                 refused(NotOffered::interval));
  STATIC_REQUIRE(
      is_offered(with_water_level(), observed(Observed::six_minute)));
}

TEST_CASE("a paired product needs both halves",
          "[core][capabilities][constexpr]") {
  STATIC_REQUIRE(is_offered(tidal(), paired(PairedGrid::six_minute)));
  STATIC_REQUIRE(is_offered(tidal(), paired(PairedGrid::hourly, Datum::msl)));
  STATIC_REQUIRE(offered(met_only(), paired(PairedGrid::hourly)) ==
                 refused(NotOffered::product));
  STATIC_REQUIRE(offered(great_lakes(), paired(PairedGrid::hourly)) ==
                 refused(NotOffered::predictions));
  constexpr auto hourly_only_tidal = [] {
    CoopsCaps caps = tidal();
    caps.observed = {Observed::hourly};
    return caps;
  };
  STATIC_REQUIRE(offered(hourly_only_tidal(), paired(PairedGrid::six_minute)) ==
                 refused(NotOffered::interval));
  STATIC_REQUIRE(is_offered(hourly_only_tidal(), paired(PairedGrid::hourly)));
  STATIC_REQUIRE(offered(tidal(), paired(PairedGrid::hourly, Datum::mtl)) ==
                 refused(NotOffered::datum));
}

TEST_CASE("met products need their sensor", "[core][capabilities][constexpr]") {
  STATIC_REQUIRE(is_offered(tidal(), met(Met::wind)));
  STATIC_REQUIRE(is_offered(tidal(), met(Met::air_pressure)));
  STATIC_REQUIRE(offered(tidal(), met(Met::humidity)) ==
                 refused(NotOffered::product));
  STATIC_REQUIRE(offered(great_lakes(), met(Met::wind)) ==
                 refused(NotOffered::product));
  STATIC_REQUIRE(is_offered(met_only(), met(Met::air_temperature)));
}

TEST_CASE("air gap needs its sensor", "[core][capabilities][constexpr]") {
  constexpr CoopsCaps bridge{.observed = {},
                             .met = {},
                             .air_gap = true,
                             .predictions = Predictions::none,
                             .datums = std::nullopt,
                             .datums_offered = {}};
  STATIC_REQUIRE(is_offered(bridge, Product{coops::AirGap{}}));
  STATIC_REQUIRE(offered(tidal(), Product{coops::AirGap{}}) ==
                 refused(NotOffered::product));
  STATIC_REQUIRE(offered(bridge, met(Met::wind)) ==
                 refused(NotOffered::product));
}

namespace {

using coops::ProductChoice;

/// The datum form is the datum-free check, then, for water level, serves:
/// for each choice at each datum.
constexpr bool datum_form_is_choice_then_datum(const CoopsCaps& caps) {
  const std::array<ProductChoice, 6> choices{
      ObservedLevel{.series = Observed::six_minute},
      ObservedLevel{.series = Observed::one_minute},
      PredictedLevel{.interval = PredictionInterval::sixty},
      ObservedVsPredicted{.grid = PairedGrid::hourly},
      Meteorological{.product = Met::wind, .interval = MetInterval::hourly},
      coops::AirGap{}};
  const std::array datums{Datum::stnd, Datum::msl, Datum::mhhw, Datum::mllw};
  for (const ProductChoice& choice : choices) {
    const bool level = not std::holds_alternative<Meteorological>(choice) and
                       not std::holds_alternative<coops::AirGap>(choice);
    for (const Datum d : datums) {
      const auto expected =
          offered(caps, choice)
              .and_then([&]() -> std::expected<void, NotOffered> {
                if (level and not serves(caps, d)) {
                  return refused(NotOffered::datum);
                }
                return {};
              });
      if (offered(caps, mov::core::coops::product_of(choice, d)) != expected) {
        return false;
      }
    }
  }
  return true;
}

}  // namespace

TEST_CASE("the datum-free offered leaves the datum out",
          "[core][capabilities][constexpr]") {
  // A datum the station does not serve refuses the product, not the choice.
  STATIC_REQUIRE(offered(met_only(), ProductChoice{ObservedLevel{
                                         .series = Observed::six_minute}}) ==
                 refused(NotOffered::product));
  STATIC_REQUIRE(offered(great_lakes(), ProductChoice{ObservedLevel{
                                            .series = Observed::one_minute}})
                     .has_value());
  STATIC_REQUIRE(
      offered(great_lakes(), observed(Observed::one_minute, Datum::mllw)) ==
      refused(NotOffered::datum));
  STATIC_REQUIRE(
      offered(subordinate(), ProductChoice{PredictedLevel{
                                 .interval = PredictionInterval::six}}) ==
      refused(NotOffered::interval));
  STATIC_REQUIRE(offered(tidal(), ProductChoice{coops::AirGap{}}) ==
                 refused(NotOffered::product));
  STATIC_REQUIRE(datum_form_is_choice_then_datum(tidal()));
  STATIC_REQUIRE(datum_form_is_choice_then_datum(great_lakes()));
  STATIC_REQUIRE(datum_form_is_choice_then_datum(met_only()));
  STATIC_REQUIRE(datum_form_is_choice_then_datum(subordinate()));
  STATIC_REQUIRE(datum_form_is_choice_then_datum(CoopsCaps{}));
  STATIC_REQUIRE(datum_form_is_choice_then_datum(eugene_island()));
  STATIC_REQUIRE(datum_form_is_choice_then_datum(big_salt_lake()));
  STATIC_REQUIRE(datum_form_is_choice_then_datum(prediction_only_with_table()));
}
