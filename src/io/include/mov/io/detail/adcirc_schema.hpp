// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The columns an ADCIRC station output has, whichever file it comes from.
// Private to mov::io (public only because the tests include it).

#pragma once

#include <cstdint>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/station_table.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/projection.hpp"

namespace mov::io::detail {

/// The system of units of a run: that of its gravitational constant.
enum class AdcircUnits : std::uint8_t { metric, english };

/// What the wind output holds: the wind, or the stress a run is driven by.
enum class AdcircWind : std::uint8_t { velocity, stress };

/// What a netCDF output says of its columns beyond their kind; the ASCII
/// output says nothing, which is the default.
struct AdcircColumns {
  AdcircUnits units{AdcircUnits::metric};
  AdcircWind wind{AdcircWind::velocity};
  /// not_stated: heights have no unit, whatever `units`.
  HeightUnit heights{HeightUnit::meters};
  friend constexpr bool operator==(const AdcircColumns&,
                                   const AdcircColumns&) = default;
};

/// The schema of a table read from an ADCIRC output of `kind` (design 5.3):
/// `water_level` (m); `current_u`, `current_v` (m s-1); `air_pressure` (m of
/// water); `wind_u`, `wind_v` (m s-1); and two generic quantities,
/// `sea_ice_area_fraction` (1) and `water_level_correction` (m). Labels are
/// the registry long names. No datum. The ASCII and the netCDF reader share
/// it, so the same run read from either file gives equal tables.
///
/// `columns.units` english: feet and ft s-1 for meters and m s-1 (a pressure
/// stays in meters of water, which is what ADCIRC says in either system).
/// `columns.wind` stress: the wind output is the generic `wind_stress_x`,
/// `wind_stress_y` (m2 s-2 or ft2 s-2, the stress over the density of water),
/// which is no wind speed.
///
/// The vector components of a model on a projected grid point along the grid's
/// axes, not east and north, so for `grid == CrsKind::projected` they are not
/// the registry's eastward and northward quantities but generic ones with CF's
/// grid names: `sea_water_x_velocity`,
/// `sea_water_y_velocity` and `x_wind`, `y_wind` (labels "grid-relative ...").
/// Rotating them by the meridian convergence is deferred.
[[nodiscard]] std::vector<core::SeriesMeta> adcirc_schema(
    AdcircKind kind, CrsKind grid, AdcircColumns columns = {});

/// The variables of an ADCIRC table: `schema[j]` over `columns[j]`, both
/// moved from. One column set per entry of the schema (asserted).
[[nodiscard]] std::vector<core::Variable> variables_of(
    std::vector<core::SeriesMeta> schema,
    std::vector<std::vector<core::Column>> columns);

}  // namespace mov::io::detail
