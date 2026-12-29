// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/detail/adcirc_schema.hpp"

#include <cassert>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/adcirc_ascii.hpp"

namespace mov::io::detail {

namespace {

core::SeriesMeta meta_of(core::Quantity q, std::optional<core::Unit> unit) {
  return core::SeriesMeta::make({.quantity = q,
                                 .label = std::string{core::info(q).long_name},
                                 .unit = std::move(unit)});
}

// A quantity the registry does not have. The tokens are valid and not in the
// registry (a test pins that).
core::SeriesMeta generic_meta(const core::GenericQuantity::Spec& quantity,
                              std::string label,
                              std::optional<core::Unit> unit) {
  return core::SeriesMeta::make(
      {.quantity = core::GenericQuantity::parse(quantity).value_or(
           core::GenericQuantity::value()),
       .label = std::move(label),
       .unit = std::move(unit)});
}

// A component along a grid axis: a generic quantity named as CF names it.
core::SeriesMeta grid_meta(std::string_view token, std::string label,
                           core::Unit unit) {
  return generic_meta({.token = token, .standard_name = token},
                      std::move(label), std::move(unit));
}

// None where the caller's user states it.
std::optional<core::Unit> unit_of_heights(const AdcircColumns& columns) {
  if (columns.heights == HeightUnit::not_stated) {
    return std::nullopt;
  }
  return core::Unit{columns.units == AdcircUnits::english
                        ? core::LengthUnit::foot
                        : core::LengthUnit::meter};
}

}  // namespace

std::vector<core::SeriesMeta> adcirc_schema(AdcircKind kind, CrsKind grid,
                                            AdcircColumns columns) {
  using core::Quantity;
  const bool english = columns.units == AdcircUnits::english;
  const core::Unit speed{english ? core::SpeedUnit::foot_per_second
                                 : core::SpeedUnit::meter_per_second};
  switch (kind) {
    case AdcircKind::elevation:
      return {meta_of(Quantity::water_level, unit_of_heights(columns))};
    case AdcircKind::velocity:
      if (grid == CrsKind::projected) {
        return {
            grid_meta("sea_water_x_velocity", "grid-relative current x", speed),
            grid_meta("sea_water_y_velocity", "grid-relative current y",
                      speed)};
      }
      return {meta_of(Quantity::current_u, speed),
              meta_of(Quantity::current_v, speed)};
    case AdcircKind::pressure:
      return {meta_of(Quantity::air_pressure,
                      core::Unit{core::PressureUnit::meter_of_water})};
    case AdcircKind::wind: {
      if (columns.wind == AdcircWind::stress) {
        const auto unit = core::parse_unit(english ? "ft2 s-2" : "m2 s-2");
        return {generic_meta({.token = "wind_stress_x", .standard_name = ""},
                             "wind stress x", unit),
                generic_meta({.token = "wind_stress_y", .standard_name = ""},
                             "wind stress y", unit)};
      }
      if (grid == CrsKind::projected) {
        return {grid_meta("x_wind", "grid-relative wind x", speed),
                grid_meta("y_wind", "grid-relative wind y", speed)};
      }
      return {meta_of(Quantity::wind_u, speed),
              meta_of(Quantity::wind_v, speed)};
    }
    case AdcircKind::ice:
      return {generic_meta({.token = "sea_ice_area_fraction",
                            .standard_name = "sea_ice_area_fraction"},
                           "sea ice concentration", core::parse_unit("1"))};
    case AdcircKind::water_level_correction:
      return {
          generic_meta({.token = "water_level_correction", .standard_name = ""},
                       "water level correction", unit_of_heights(columns))};
  }
  return {};
}

std::vector<core::Variable> variables_of(
    std::vector<core::SeriesMeta> schema,
    std::vector<std::vector<core::Column>> columns) {
  assert(schema.size() == columns.size());
  return core::to_vector(std::views::zip(schema, columns) |
                         std::views::transform([](auto component) {
                           auto& [meta, per_station] = component;
                           return core::Variable{
                               .meta = std::move(meta),
                               .per_station = std::move(per_station)};
                         }));
}

}  // namespace mov::io::detail
