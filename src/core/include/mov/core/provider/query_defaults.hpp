// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <variant>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"

/// What the Query tab starts at for a newly selected station
/// (docs/gui-design.md section 4.7): per provider, an order of preference
/// and the first entry the station offers.
namespace mov::core::coops {

/// MLLW, then the tidal datums from high to low, NAVD88 and IGLD85, and the
/// station datum last: every station serves STND, so the order always ends
/// in an offered datum.
inline constexpr std::array default_datum_order{
    Datum::mllw, Datum::mhhw,   Datum::mhw,    Datum::mtl, Datum::msl,
    Datum::mlw,  Datum::navd88, Datum::igld85, Datum::stnd};
static_assert(default_datum_order.size() == every_datum.size() and
              std::ranges::is_permutation(default_datum_order, every_datum) and
              default_datum_order.back() == Datum::stnd);

/// The first datum of default_datum_order the station offers (STND at
/// worst).
[[nodiscard]] constexpr Datum default_datum(
    const Capabilities<provider::Coops>& caps) noexcept {
  const auto found =
      std::ranges::find_if(default_datum_order, [&caps](Datum d) {
        return d == Datum::stnd or caps.datums_offered.contains(d);
      });
  return *found;  // STND is last and always matches
}

/// Water level first: observed against predicted (the 6-minute grid, then
/// hourly), observed alone (6-minute, hourly, 1-minute), then predictions
/// alone at 6 minutes (a prediction-only station). Then the met products
/// at 6 minutes, wind, pressure and the temperatures first (the order of
/// NDBC's default column), and air gap last: the station-type table's order.
inline constexpr auto default_product_order = std::to_array<ProductChoice>({
    ObservedVsPredicted{.grid = PairedGrid::six_minute},
    ObservedVsPredicted{.grid = PairedGrid::hourly},
    ObservedLevel{.series = Observed::six_minute},
    ObservedLevel{.series = Observed::hourly},
    ObservedLevel{.series = Observed::one_minute},
    PredictedLevel{.interval = PredictionInterval::six},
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
});

/// The first product of default_product_order the station offers at its
/// default datum; nullopt for a station that offers none (no water level,
/// harmonic predictions, met sensor or air gap).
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

}  // namespace mov::core::coops

namespace mov::core::usgs {

/// Water level against a datum (62620 NAVD88, 62619 NGVD29), then gage
/// height (00065), then discharge (00060): the parameters of the map's
/// sites (decision 33), water level first.
inline constexpr std::array default_parameter_order{
    *ParameterCode::make("62620"), *ParameterCode::make("62619"),
    *ParameterCode::make("00065"), *ParameterCode::make("00060")};

/// The continuous series of the first parameter of default_parameter_order
/// that the site has a Primary instantaneous series of, at the sublocation
/// map_default chooses; nullopt when it has none of them.
[[nodiscard]] std::optional<ByParameter> default_series(const SeriesSet& site);

}  // namespace mov::core::usgs

namespace mov::core::ndbc {

/// Wind speed (WSPD), then wave height (WVHT), air pressure (PRES), air
/// temperature (ATMP) and water temperature (WTMP).
inline constexpr std::array default_column_order{
    Quantity::wind_speed, Quantity::wave_height, Quantity::air_pressure,
    Quantity::air_temperature, Quantity::water_temperature};

/// The first quantity of default_column_order among `available` (the
/// columns a result holds data in); nullopt when none is.
[[nodiscard]] constexpr std::optional<Quantity> default_column(
    std::span<const QuantityId> available) noexcept {
  const auto has = [available](Quantity q) {
    return std::ranges::any_of(available, [q](const QuantityId& id) {
      const Quantity* known = std::get_if<Quantity>(&id);
      return known != nullptr and *known == q;
    });
  };
  const auto found = std::ranges::find_if(default_column_order, has);
  if (found == default_column_order.end()) {
    return std::nullopt;
  }
  return *found;
}

}  // namespace mov::core::ndbc
