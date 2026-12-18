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

/// The Query tab's NDBC column menu (docs/gui-design.md section 4.7). Every
/// standard-met column comes in one request (core::ndbc::Query), so the
/// column is a choice of what to show, not of what to fetch.
namespace mov::view {

/// A row of the NDBC column menu, by name: the only columns a choice
/// holds (NdbcChoice).
enum class NdbcColumn : std::uint8_t {
  wind_speed,
  wave_height,
  air_pressure,
  air_temperature,
  water_temperature,
  wind_direction,
  wind_gust,
  dominant_wave_period,
  average_wave_period,
  wave_direction,
  dew_point,
  visibility,
  water_level,
};

/// One row of the NDBC column menu: the column, its label and its
/// registry quantity.
struct NdbcColumnRow {
  NdbcColumn column;
  std::string_view label;
  core::Quantity quantity;
  friend constexpr bool operator==(const NdbcColumnRow&,
                                   const NdbcColumnRow&) = default;
};

/// The standard-met columns of a registry quantity, in menu order, indexed
/// by NdbcColumn: core::ndbc::default_column_order first (wind speed, wave
/// height, air pressure, air and water temperature), then wind direction
/// and gust, the wave periods and direction, dew point, visibility and the
/// water level (TIDE). Pressure tendency (PTDY) has no registry quantity
/// and no row.
inline constexpr std::array ndbc_column_menu{
    NdbcColumnRow{.column = NdbcColumn::wind_speed,
                  .label = "Wind speed",
                  .quantity = core::Quantity::wind_speed},
    NdbcColumnRow{.column = NdbcColumn::wave_height,
                  .label = "Wave height",
                  .quantity = core::Quantity::wave_height},
    NdbcColumnRow{.column = NdbcColumn::air_pressure,
                  .label = "Air pressure",
                  .quantity = core::Quantity::air_pressure},
    NdbcColumnRow{.column = NdbcColumn::air_temperature,
                  .label = "Air temperature",
                  .quantity = core::Quantity::air_temperature},
    NdbcColumnRow{.column = NdbcColumn::water_temperature,
                  .label = "Water temperature",
                  .quantity = core::Quantity::water_temperature},
    NdbcColumnRow{.column = NdbcColumn::wind_direction,
                  .label = "Wind direction",
                  .quantity = core::Quantity::wind_direction},
    NdbcColumnRow{.column = NdbcColumn::wind_gust,
                  .label = "Wind gust",
                  .quantity = core::Quantity::wind_gust},
    NdbcColumnRow{.column = NdbcColumn::dominant_wave_period,
                  .label = "Dominant wave period",
                  .quantity = core::Quantity::wave_period_dominant},
    NdbcColumnRow{.column = NdbcColumn::average_wave_period,
                  .label = "Average wave period",
                  .quantity = core::Quantity::wave_period_average},
    NdbcColumnRow{.column = NdbcColumn::wave_direction,
                  .label = "Wave direction",
                  .quantity = core::Quantity::wave_direction},
    NdbcColumnRow{.column = NdbcColumn::dew_point,
                  .label = "Dew point",
                  .quantity = core::Quantity::dew_point},
    NdbcColumnRow{.column = NdbcColumn::visibility,
                  .label = "Visibility",
                  .quantity = core::Quantity::visibility},
    NdbcColumnRow{.column = NdbcColumn::water_level,
                  .label = "Water level",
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
  const auto& order = core::ndbc::default_column_order;
  const auto once = [](const auto& value, auto projection) {
    return std::ranges::count(ndbc_column_menu, value, projection) == 1;
  };
  return std::ranges::equal(order.begin(), order.end(),
                            ndbc_column_menu.begin(),
                            ndbc_column_menu.begin() + order.size(), {}, {},
                            &NdbcColumnRow::quantity) and
         std::ranges::all_of(ndbc_column_menu, [&](const NdbcColumnRow& row) {
           return not row.label.empty() and
                  once(row.label, &NdbcColumnRow::label) and
                  once(row.quantity, &NdbcColumnRow::quantity);
         });
}
static_assert(valid_ndbc_column_menu());

}  // namespace detail

}  // namespace mov::view
