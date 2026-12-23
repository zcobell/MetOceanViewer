// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// STATIC_REQUIRE checks for the station types of decision 70
// (mov/core/provider/station_type.hpp): the table, the tokens, and the
// rule per provider.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"

namespace core = mov::core;
namespace coops = mov::core::coops;
namespace provider = mov::core::provider;

using coops::Met;
using coops::Observed;
using coops::Predictions;
using core::DataSource;
using core::OtherProviderTypeToken;
using core::StationType;
using core::StationTypeTokenError;
using core::TypeSet;
using core::UnknownTypeToken;
using CoopsCaps = core::Capabilities<provider::Coops>;
using UsgsCaps = core::Capabilities<provider::Usgs>;
using NdbcCaps = core::Capabilities<provider::Ndbc>;

namespace {

struct CoopsFacts {
  bool observed;
  bool met;
  bool air_gap;
  Predictions predictions;
};

constexpr CoopsCaps coops_caps(CoopsFacts f) {
  return {.observed = f.observed ? coops::ObservedSet{Observed::six_minute}
                                 : coops::ObservedSet{},
          .met = f.met ? coops::MetSet{Met::wind} : coops::MetSet{},
          .air_gap = f.air_gap,
          .predictions = f.predictions,
          .datums = std::nullopt,
          .datums_offered = {}};
}

constexpr TypeSet coops_types(CoopsFacts f) {
  return core::station_types(coops_caps(f));
}

constexpr TypeSet ndbc_types(std::string_view platform) {
  // Not const: GCC 14 refuses a const std::string initialized in a constant
  // expression ("modifying a const object").
  // NOLINTNEXTLINE(misc-const-correctness): GCC 14, see above
  NdbcCaps caps{
      .owner = {},
      .program = {},
      .platform_type = *core::StationText::make(std::string{platform}),
      .elevation = std::nullopt};
  return core::station_types(caps);
}

/// Whether every member of `set` is one of P's types.
template <class P>
constexpr bool within_provider(TypeSet set) {
  return std::ranges::all_of(core::every_station_type, [set](StationType t) {
    return not set.contains(t) or core::source_of(t) == P::source;
  });
}

constexpr TypeSet water_level{StationType::coops_water_level};
constexpr TypeSet met{StationType::coops_met};
constexpr TypeSet air_gap{StationType::coops_air_gap};
constexpr TypeSet predictions{StationType::coops_predictions};

}  // namespace

TEST_CASE("the type table names each type once, by provider",
          "[core][station_type][constexpr]") {
  // Each token is its network's token, '.', and its name (decision 116).
  STATIC_REQUIRE(core::to_token(StationType::coops_water_level) ==
                 "noaa_coops.water_level");
  STATIC_REQUIRE(core::to_token(StationType::coops_met) == "noaa_coops.met");
  STATIC_REQUIRE(core::to_token(StationType::coops_air_gap) ==
                 "noaa_coops.air_gap");
  STATIC_REQUIRE(core::to_token(StationType::coops_predictions) ==
                 "noaa_coops.predictions");
  STATIC_REQUIRE(core::to_token(StationType::usgs_stream) == "usgs.stream");
  STATIC_REQUIRE(core::to_token(StationType::ndbc_buoy) == "ndbc.buoy");
  STATIC_REQUIRE(core::to_token(StationType::ndbc_fixed) == "ndbc.fixed");
  STATIC_REQUIRE(core::name_of(StationType::coops_water_level) ==
                 "water_level");
  STATIC_REQUIRE(core::name_of(StationType::usgs_stream) == "stream");
  STATIC_REQUIRE(core::name_of(StationType::ndbc_fixed) == "fixed");

  // The guard of every_station_type: the last enumerator is its last entry.
  STATIC_REQUIRE(core::is_last(StationType::ndbc_fixed));
  STATIC_REQUIRE_FALSE(core::is_last(StationType::coops_water_level));
  STATIC_REQUIRE(core::is_last(core::every_station_type.back()));

  STATIC_REQUIRE(core::source_of(StationType::coops_predictions) ==
                 DataSource::noaa_coops);
  STATIC_REQUIRE(core::source_of(StationType::usgs_stream) == DataSource::usgs);
  STATIC_REQUIRE(core::source_of(StationType::ndbc_fixed) == DataSource::ndbc);

  STATIC_REQUIRE(std::ranges::equal(
      core::station_types_of<provider::Coops>(),
      std::array{StationType::coops_water_level, StationType::coops_met,
                 StationType::coops_air_gap, StationType::coops_predictions}));
  STATIC_REQUIRE(std::ranges::equal(core::station_types_of<provider::Usgs>(),
                                    std::array{StationType::usgs_stream}));
  STATIC_REQUIRE(std::ranges::equal(
      core::station_types_of<provider::Ndbc>(),
      std::array{StationType::ndbc_buoy, StationType::ndbc_fixed}));
  // A harmonics file has no station types (yet: H9).
  STATIC_REQUIRE(core::station_types_of<provider::Harmonics>().empty());

  // every_type_of: the same types as a set.
  STATIC_REQUIRE(core::every_type_of<provider::Coops>() ==
                 TypeSet{StationType::coops_water_level, StationType::coops_met,
                         StationType::coops_air_gap,
                         StationType::coops_predictions});
  STATIC_REQUIRE(core::every_type_of<provider::Usgs>() ==
                 TypeSet{StationType::usgs_stream});
  STATIC_REQUIRE(core::every_type_of<provider::Ndbc>() ==
                 TypeSet{StationType::ndbc_buoy, StationType::ndbc_fixed});
  STATIC_REQUIRE(core::every_type_of<provider::Harmonics>().empty());
}

TEST_CASE("a station serves something exactly when it has a type",
          "[core][station_type][constexpr]") {
  // Decision 91: the catalogs' one keep rule.
  STATIC_REQUIRE(
      core::serves_anything(coops_caps({.observed = true,
                                        .met = false,
                                        .air_gap = false,
                                        .predictions = Predictions::none})));
  STATIC_REQUIRE(core::serves_anything(
      coops_caps({.observed = false,
                  .met = false,
                  .air_gap = false,
                  .predictions = Predictions::any_interval})));
  // No sensor: subordinate (high and low waters only) or no predictions.
  STATIC_REQUIRE(not core::serves_anything(
      coops_caps({.observed = false,
                  .met = false,
                  .air_gap = false,
                  .predictions = Predictions::hilo_only})));
  STATIC_REQUIRE(not core::serves_anything(
      coops_caps({.observed = false,
                  .met = false,
                  .air_gap = false,
                  .predictions = Predictions::none})));
  // A USGS site and an NDBC station always have a type.
  STATIC_REQUIRE(core::serves_anything(UsgsCaps{}));
  STATIC_REQUIRE(core::serves_anything(NdbcCaps{}));
}

TEST_CASE("a type token parses back for its provider only",
          "[core][station_type][constexpr]") {
  STATIC_REQUIRE(std::ranges::all_of(core::every_station_type, [](auto t) {
    const auto token = core::to_token(t);
    const auto parsed = core::source_of(t) == DataSource::noaa_coops
                            ? core::parse_station_type<provider::Coops>(token)
                        : core::source_of(t) == DataSource::usgs
                            ? core::parse_station_type<provider::Usgs>(token)
                            : core::parse_station_type<provider::Ndbc>(token);
    return parsed == t;
  }));
  // A name parses for its own provider; another provider's type is
  // recognised by its token only.
  STATIC_REQUIRE(std::ranges::all_of(core::every_station_type, [](auto t) {
    return core::parse_station_type_token(core::to_token(t)) == t;
  }));
  STATIC_REQUIRE(core::parse_station_type<provider::Coops>("water_level") ==
                 StationType::coops_water_level);
  STATIC_REQUIRE(core::parse_station_type<provider::Ndbc>("buoy") ==
                 StationType::ndbc_buoy);
  STATIC_REQUIRE(core::parse_station_type<provider::Usgs>("noaa_coops.met") ==
                 std::unexpected{StationTypeTokenError{OtherProviderTypeToken{
                     .owner = core::DataSource::noaa_coops}}});
  STATIC_REQUIRE(core::parse_station_type<provider::Coops>("ndbc.buoy") ==
                 std::unexpected{StationTypeTokenError{
                     OtherProviderTypeToken{.owner = core::DataSource::ndbc}}});
  STATIC_REQUIRE(core::parse_station_type<provider::Coops>("buoy") ==
                 std::unexpected{StationTypeTokenError{UnknownTypeToken{}}});
  STATIC_REQUIRE(
      core::parse_station_type<provider::Usgs>("noaa_coops.stream") ==
      std::unexpected{StationTypeTokenError{UnknownTypeToken{}}});
  STATIC_REQUIRE_FALSE(core::parse_station_type_token("water_level"));
  STATIC_REQUIRE(core::parse_station_type<provider::Coops>("Met") ==
                 std::unexpected{StationTypeTokenError{UnknownTypeToken{}}});
  STATIC_REQUIRE(core::parse_station_type<provider::Coops>("") ==
                 std::unexpected{StationTypeTokenError{UnknownTypeToken{}}});
  STATIC_REQUIRE(core::parse_station_type<provider::Ndbc>("buoys") ==
                 std::unexpected{StationTypeTokenError{UnknownTypeToken{}}});
}

TEST_CASE("CO-OPS types follow the sensors; predictions only without one",
          "[core][station_type][constexpr]") {
  using enum Predictions;
  // One row per combination: observed, met, air gap, predictions.
  STATIC_REQUIRE(coops_types({true, false, false, none}) == water_level);
  STATIC_REQUIRE(coops_types({false, true, false, none}) == met);
  STATIC_REQUIRE(coops_types({false, false, true, none}) == air_gap);
  STATIC_REQUIRE(coops_types({false, false, false, any_interval}) ==
                 predictions);
  // A gauge with predictions stays a gauge (decision 60).
  STATIC_REQUIRE(coops_types({true, false, false, any_interval}) ==
                 water_level);
  STATIC_REQUIRE(coops_types({true, true, false, any_interval}) ==
                 (water_level | met));
  STATIC_REQUIRE(coops_types({false, true, false, any_interval}) == met);
  STATIC_REQUIRE(coops_types({false, false, true, any_interval}) == air_gap);
  STATIC_REQUIRE(coops_types({true, true, true, none}) ==
                 (water_level | met | air_gap));
  // A subordinate station serves high and low waters only: no type.
  STATIC_REQUIRE(coops_types({false, false, false, hilo_only}).empty());
  STATIC_REQUIRE(coops_types({false, true, false, hilo_only}) == met);
  STATIC_REQUIRE(coops_types({false, false, false, none}).empty());

  STATIC_REQUIRE(std::ranges::all_of(
      std::array{none, hilo_only, any_interval}, [](Predictions p) {
        return std::ranges::all_of(
            std::array{0, 1, 2, 3, 4, 5, 6, 7}, [p](int bits) {
              return within_provider<provider::Coops>(coops_types(
                  {(bits & 1) != 0, (bits & 2) != 0, (bits & 4) != 0, p}));
            });
      }));
}

TEST_CASE("every USGS site is a stream gauge",
          "[core][station_type][constexpr]") {
  STATIC_REQUIRE(core::station_types(UsgsCaps{}) ==
                 TypeSet{StationType::usgs_stream});
}

TEST_CASE("an NDBC station is a buoy by its platform type, else fixed",
          "[core][station_type][constexpr]") {
  constexpr TypeSet buoy{StationType::ndbc_buoy};
  constexpr TypeSet fixed{StationType::ndbc_fixed};
  // The platform types of activestations.xml (2026-12-15), decision 70.
  STATIC_REQUIRE(ndbc_types("buoy") == buoy);
  STATIC_REQUIRE(ndbc_types("tao") == buoy);
  STATIC_REQUIRE(ndbc_types("dart") == buoy);
  STATIC_REQUIRE(ndbc_types("usv") == buoy);
  STATIC_REQUIRE(ndbc_types("fixed") == fixed);
  STATIC_REQUIRE(ndbc_types("oilrig") == fixed);
  STATIC_REQUIRE(ndbc_types("other") == fixed);
  // Exact: no case folding, no trimming; an unknown or empty type is fixed.
  STATIC_REQUIRE(ndbc_types("Buoy") == fixed);
  STATIC_REQUIRE(ndbc_types(" buoy") == fixed);
  STATIC_REQUIRE(ndbc_types("glider") == fixed);
  STATIC_REQUIRE(ndbc_types("") == fixed);
  STATIC_REQUIRE(within_provider<provider::Ndbc>(ndbc_types("buoy")));
}
