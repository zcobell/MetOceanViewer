// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Unit systems (decision 42, docs/core-design.md section 2.14): metric or
// English, one unit per convertible family. The values convert through
// core::convert, never by a factor of their own.

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <variant>

#include "mov/core/daily_series.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"

namespace mov::core {

enum class UnitSystem : std::uint8_t { metric, english };

/// The unit of each convertible family in one system. Conductivity and the
/// units of no family (percent, degree, s, 1, foreign text) have no entry:
/// a system leaves them as they are.
struct SystemUnits {
  LengthUnit length;
  /// Visibility: a distance, not a height (nautical miles in English, as
  /// NOAA CO-OPS and NDBC report it; feet would read as an error).
  LengthUnit distance;
  SpeedUnit speed;
  PressureUnit pressure;
  TemperatureUnit temperature;
  DischargeUnit discharge;
  friend constexpr bool operator==(const SystemUnits&,
                                   const SystemUnits&) = default;
};

namespace detail {

/// The registry's canonical units (station-netcdf.md section 6): what a
/// station netCDF file stores.
inline constexpr SystemUnits metric_units{
    .length = LengthUnit::meter,
    .distance = LengthUnit::meter,
    .speed = SpeedUnit::meter_per_second,
    .pressure = PressureUnit::hectopascal,
    .temperature = TemperatureUnit::celsius,
    .discharge = DischargeUnit::cubic_meter_per_second};

/// NOAA CO-OPS's `units=english` (feet, knots, mb, degF, nautical miles),
/// v4's English choice, and USGS's cubic feet per second.
inline constexpr SystemUnits english_units{
    .length = LengthUnit::foot,
    .distance = LengthUnit::nautical_mile,
    .speed = SpeedUnit::knot,
    .pressure = PressureUnit::millibar,
    .temperature = TemperatureUnit::fahrenheit,
    .discharge = DischargeUnit::cubic_foot_per_second};

}  // namespace detail

[[nodiscard]] constexpr const SystemUnits& units_of(
    UnitSystem system) noexcept {
  switch (system) {
    case UnitSystem::metric:
      break;
    case UnitSystem::english:
      return detail::english_units;
  }
  return detail::metric_units;
}

/// The unit `system` gives a series of `quantity` whose unit is `from`:
///  - UnknownUnit when `from` is unset (there is nothing to convert from);
///  - IncompatibleUnits{from, canonical} when `quantity` is a registry
///    quantity (other than `difference`) and `from` is not of its canonical
///    unit's family (a water level in degC or in `ft NGVD`, a humidity in m;
///    the units of no family count as one family);
///  - otherwise the system's unit of from's family (`distance` for
///    `visibility`), or `from` itself for conductivity and for a unit of no
///    family.
[[nodiscard]] std::expected<Unit, UnitError> unit_in(
    UnitSystem system, const QuantityId& quantity,
    const std::optional<Unit>& from);

/// The series in unit_in's unit (core::convert): its errors, or convert's.
/// A series already in that unit is returned unchanged.
[[nodiscard]] std::expected<TimeSeries, UnitError> convert(TimeSeries s,
                                                           UnitSystem system);

/// The daily values in unit_in's unit.
[[nodiscard]] std::expected<DailySeries, DailyUnitError> convert(
    DailySeries d, UnitSystem system);

}  // namespace mov::core
