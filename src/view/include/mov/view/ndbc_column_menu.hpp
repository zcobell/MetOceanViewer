// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>
#include <utility>

#include "mov/core/enum_table.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/quantity.hpp"
#include "mov/view/menu_rows.hpp"

/// The Details bar's NDBC column menu (docs/gui-design.md section 4.7). Every
/// standard-met column comes in one request (core::ndbc::Query), so the
/// column is a choice of what to show, not of what to fetch.
namespace mov::view {

/// The NDBC column menu's groups, as their headings read.
inline constexpr std::string_view ndbc_wind_group = "Wind";
inline constexpr std::string_view ndbc_waves_group = "Waves";
inline constexpr std::string_view ndbc_air_group = "Air";
inline constexpr std::string_view ndbc_water_group = "Water";

/// A row of the NDBC column menu, by name: the only columns a choice
/// holds (NdbcChoice). In menu order.
enum class NdbcColumn : std::uint8_t {
  wind_speed,
  wind_direction,
  wind_gust,
  wave_height,
  dominant_wave_period,
  average_wave_period,
  wave_direction,
  air_pressure,
  air_temperature,
  dew_point,
  visibility,
  water_temperature,
  water_level,
};

/// One row of the NDBC column menu: the column, its label, its group and
/// its registry quantity.
struct NdbcColumnRow {
  NdbcColumn column;
  std::string_view label;
  std::string_view group;
  core::Quantity quantity;
  friend constexpr bool operator==(const NdbcColumnRow&,
                                   const NdbcColumnRow&) = default;
};

/// The standard-met columns of a registry quantity, in menu order, indexed
/// by NdbcColumn, by group: wind (speed, direction, gust), waves (height,
/// the dominant and average periods, direction), air (pressure,
/// temperature, dew point, visibility) and water (temperature, and the
/// water level, TIDE). Pressure tendency (PTDY) has no registry quantity
/// and no row. Each column of core::ndbc::default_column_order has one.
inline constexpr std::array ndbc_column_menu{
    NdbcColumnRow{.column = NdbcColumn::wind_speed,
                  .label = "Wind speed",
                  .group = ndbc_wind_group,
                  .quantity = core::Quantity::wind_speed},
    NdbcColumnRow{.column = NdbcColumn::wind_direction,
                  .label = "Wind direction",
                  .group = ndbc_wind_group,
                  .quantity = core::Quantity::wind_direction},
    NdbcColumnRow{.column = NdbcColumn::wind_gust,
                  .label = "Wind gust",
                  .group = ndbc_wind_group,
                  .quantity = core::Quantity::wind_gust},
    NdbcColumnRow{.column = NdbcColumn::wave_height,
                  .label = "Wave height",
                  .group = ndbc_waves_group,
                  .quantity = core::Quantity::wave_height},
    NdbcColumnRow{.column = NdbcColumn::dominant_wave_period,
                  .label = "Dominant wave period",
                  .group = ndbc_waves_group,
                  .quantity = core::Quantity::wave_period_dominant},
    NdbcColumnRow{.column = NdbcColumn::average_wave_period,
                  .label = "Average wave period",
                  .group = ndbc_waves_group,
                  .quantity = core::Quantity::wave_period_average},
    NdbcColumnRow{.column = NdbcColumn::wave_direction,
                  .label = "Wave direction",
                  .group = ndbc_waves_group,
                  .quantity = core::Quantity::wave_direction},
    NdbcColumnRow{.column = NdbcColumn::air_pressure,
                  .label = "Air pressure",
                  .group = ndbc_air_group,
                  .quantity = core::Quantity::air_pressure},
    NdbcColumnRow{.column = NdbcColumn::air_temperature,
                  .label = "Air temperature",
                  .group = ndbc_air_group,
                  .quantity = core::Quantity::air_temperature},
    NdbcColumnRow{.column = NdbcColumn::dew_point,
                  .label = "Dew point",
                  .group = ndbc_air_group,
                  .quantity = core::Quantity::dew_point},
    NdbcColumnRow{.column = NdbcColumn::visibility,
                  .label = "Visibility",
                  .group = ndbc_air_group,
                  .quantity = core::Quantity::visibility},
    NdbcColumnRow{.column = NdbcColumn::water_temperature,
                  .label = "Water temperature",
                  .group = ndbc_water_group,
                  .quantity = core::Quantity::water_temperature},
    NdbcColumnRow{.column = NdbcColumn::water_level,
                  .label = "Water level",
                  .group = ndbc_water_group,
                  .quantity = core::Quantity::water_level},
};
static_assert(core::indexed_by_enumerator(ndbc_column_menu,
                                          &NdbcColumnRow::column));

/// The registry quantity of `column`.
[[nodiscard]] constexpr core::Quantity quantity_of(NdbcColumn column) noexcept {
  return ndbc_column_menu[std::to_underlying(column)].quantity;
}

namespace detail {

[[nodiscard]] constexpr bool valid_ndbc_column_menu() noexcept {
  const auto once = [](const auto& value, auto projection) {
    return std::ranges::count(ndbc_column_menu, value, projection) == 1;
  };
  return groups_contiguous(ndbc_column_menu, &NdbcColumnRow::group) and
         std::ranges::all_of(core::ndbc::default_column_order,
                             [&](core::Quantity q) {
                               return once(q, &NdbcColumnRow::quantity);
                             }) and
         std::ranges::all_of(ndbc_column_menu, [&](const NdbcColumnRow& row) {
           return not row.label.empty() and not row.group.empty() and
                  once(row.label, &NdbcColumnRow::label) and
                  once(row.quantity, &NdbcColumnRow::quantity);
         });
}
static_assert(valid_ndbc_column_menu());

}  // namespace detail

}  // namespace mov::view
