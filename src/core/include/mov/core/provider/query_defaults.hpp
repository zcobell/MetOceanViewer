// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <optional>
#include <variant>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"

/// What the query starts at for a newly selected station
/// (docs/gui-design.md section 4.7): per provider, an order of preference
/// and the first entry the station offers.
namespace mov::core::coops {

/// MSL, which modelers compare with (decision 151), then MLLW, the other tidal
/// datums from high to low, NAVD88 and IGLD85, and the station datum last. A
/// station with an observed series serves STND and one without serves MSL
/// (serves), so the order always holds a datum the station serves.
inline constexpr std::array default_datum_order{
    Datum::msl, Datum::mllw,   Datum::mhhw,   Datum::mhw, Datum::mtl,
    Datum::mlw, Datum::navd88, Datum::igld85, Datum::stnd};
static_assert(default_datum_order.size() == every_datum.size() and
              std::ranges::is_permutation(default_datum_order, every_datum) and
              default_datum_order.back() == Datum::stnd);

/// The first datum of default_datum_order the station serves (STND at
/// worst for a station with an observed series, MSL for one without).
[[nodiscard]] constexpr Datum default_datum(
    const Capabilities<provider::Coops>& caps) noexcept {
  // Found: serves holds STND or MSL, both in the order.
  return *std::ranges::find_if(default_datum_order,
                               [&caps](Datum d) { return serves(caps, d); });
}

/// Observed against predicted (the 6-minute grid, then hourly), observed
/// alone (6-minute, hourly, 1-minute); the met products at 6 minutes, wind,
/// pressure and the temperatures first (NDBC's default column order); air
/// gap; and predictions alone last, so a met or air-gap station that is
/// also a harmonic prediction station starts at its sensor.
inline constexpr auto default_product_order = std::to_array<ProductChoice>({
    ObservedVsPredicted{.grid = PairedGrid::six_minute},
    ObservedVsPredicted{.grid = PairedGrid::hourly},
    ObservedLevel{.series = Observed::six_minute},
    ObservedLevel{.series = Observed::hourly},
    ObservedLevel{.series = Observed::one_minute},
    Meteorological{.product = Met::wind, .interval = MetInterval::six_minute},
    Meteorological{.product = Met::air_pressure,
                   .interval = MetInterval::six_minute},
    Meteorological{.product = Met::air_temperature,
                   .interval = MetInterval::six_minute},
    Meteorological{.product = Met::water_temperature,
                   .interval = MetInterval::six_minute},
    Meteorological{.product = Met::humidity,
                   .interval = MetInterval::six_minute},
    Meteorological{.product = Met::conductivity,
                   .interval = MetInterval::six_minute},
    Meteorological{.product = Met::salinity,
                   .interval = MetInterval::six_minute},
    Meteorological{.product = Met::visibility,
                   .interval = MetInterval::six_minute},
    AirGap{},
    PredictedLevel{.interval = PredictionInterval::six},
});

// Every met product is in the order once, so every met station has a
// default. (holds_alternative and get, not get_if: GCC 14 with ASan cannot
// compare the address of a static object with null in a constant
// expression.)
static_assert(std::ranges::all_of(every_met, [](Met m) {
  return std::ranges::count_if(default_product_order, [m](const auto& c) {
           return std::holds_alternative<Meteorological>(c) and
                  std::get<Meteorological>(c).product == m;
         }) == 1;
}));

/// The first product of default_product_order the station offers at its
/// default datum; nullopt for a station that offers none (it has no station
/// type: station_types).
[[nodiscard]] constexpr std::optional<ProductChoice> default_product(
    const Capabilities<provider::Coops>& caps) noexcept {
  const Datum datum = default_datum(caps);
  const auto found =
      std::ranges::find_if(default_product_order, [&](const ProductChoice& c) {
        return offered(caps, product_of(c, datum)).has_value();
      });
  if (found == default_product_order.end()) {
    return std::nullopt;
  }
  return *found;
}

/// The query a newly selected station starts at: its default product at
/// its default datum over `range`; nullopt when it offers no product.
[[nodiscard]] constexpr std::optional<Query> default_query(
    const Capabilities<provider::Coops>& caps, const QueryRange& range) {
  return default_product(caps).transform([&](const ProductChoice& product) {
    return Query{
        .range = range, .product = product, .datum = default_datum(caps)};
  });
}

}  // namespace mov::core::coops

namespace mov::core::usgs {

/// Water level against a datum (62620 NAVD88, 62619 NGVD29), then gage
/// height (00065), then discharge (00060): the map's parameters, water
/// level first.
inline constexpr std::array default_parameter_order{
    *ParameterCode::make("62620"), *ParameterCode::make("62619"),
    *ParameterCode::make("00065"), *ParameterCode::make("00060")};
static_assert(std::ranges::is_permutation(default_parameter_order,
                                          map_parameters));

/// The continuous series of the first parameter of default_parameter_order
/// that the site has a Primary instantaneous series of, at the sublocation
/// map_default chooses; nullopt when it has none of them.
[[nodiscard]] std::optional<ByParameter> default_series(const SiteSeries& site);

/// The series a fetch of a newly selected site asks for
/// (docs/gui-design.md section 4.3): the wanted parameter, at the
/// sublocation map_default chooses, when the site has a Primary
/// instantaneous series of it; else default_series. nullopt: there is
/// nothing to ask the site.
[[nodiscard]] std::optional<ByParameter> choose_series(
    const SiteSeries& site, const std::optional<ParameterCode>& wanted);

/// The query a newly selected site starts at: its default series over
/// `range`; nullopt when it has none.
[[nodiscard]] std::optional<Query> default_query(const SiteSeries& site,
                                                 const QueryRange& range);

}  // namespace mov::core::usgs

namespace mov::core::ndbc {

/// Wind speed (WSPD), then wave height (WVHT), air pressure (PRES), air
/// temperature (ATMP) and water temperature (WTMP).
inline constexpr std::array default_column_order{
    Quantity::wind_speed, Quantity::wave_height, Quantity::air_pressure,
    Quantity::air_temperature, Quantity::water_temperature};

/// The first quantity of default_column_order that `has` (whether a result
/// holds data in the column); nullopt when it has none of them. A loop over
/// values rather than find_if and a dereference: with a predicate that
/// holds for none, GCC 14 at -O2 inlines the end iterator's dereference on
/// the path the check excludes and reports it (-Warray-bounds).
template <std::predicate<Quantity> Has>
[[nodiscard]] constexpr std::optional<Quantity> default_column(Has has) {
  for (const Quantity quantity : default_column_order) {
    if (has(quantity)) {
      return quantity;
    }
  }
  return std::nullopt;
}

}  // namespace mov::core::ndbc
