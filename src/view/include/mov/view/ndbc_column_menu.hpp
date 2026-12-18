// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <string_view>

#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/quantity.hpp"

/// The Query tab's NDBC column menu (docs/gui-design.md section 4.7). Every
/// standard-met column comes in one request (core::ndbc::Query), so the
/// column is a choice of what to show, not of what to fetch.
namespace mov::view {

/// One row of the NDBC column menu: its label and the column's quantity.
struct NdbcColumnRow {
  std::string_view label;
  core::Quantity column;
  friend constexpr bool operator==(const NdbcColumnRow&,
                                   const NdbcColumnRow&) = default;
};

/// The standard-met columns of a registry quantity, in menu order:
/// core::ndbc::default_column_order first (wind speed, wave height, air
/// pressure, air and water temperature), then wind direction and gust, the
/// wave periods and direction, dew point, visibility and the water level
/// (TIDE). Pressure tendency (PTDY) has no registry quantity and no row.
inline constexpr std::array ndbc_column_menu{
    NdbcColumnRow{.label = "Wind speed", .column = core::Quantity::wind_speed},
    NdbcColumnRow{.label = "Wave height",
                  .column = core::Quantity::wave_height},
    NdbcColumnRow{.label = "Air pressure",
                  .column = core::Quantity::air_pressure},
    NdbcColumnRow{.label = "Air temperature",
                  .column = core::Quantity::air_temperature},
    NdbcColumnRow{.label = "Water temperature",
                  .column = core::Quantity::water_temperature},
    NdbcColumnRow{.label = "Wind direction",
                  .column = core::Quantity::wind_direction},
    NdbcColumnRow{.label = "Wind gust", .column = core::Quantity::wind_gust},
    NdbcColumnRow{.label = "Dominant wave period",
                  .column = core::Quantity::wave_period_dominant},
    NdbcColumnRow{.label = "Average wave period",
                  .column = core::Quantity::wave_period_average},
    NdbcColumnRow{.label = "Wave direction",
                  .column = core::Quantity::wave_direction},
    NdbcColumnRow{.label = "Dew point", .column = core::Quantity::dew_point},
    NdbcColumnRow{.label = "Visibility", .column = core::Quantity::visibility},
    NdbcColumnRow{.label = "Water level",
                  .column = core::Quantity::water_level},
};

namespace detail {

[[nodiscard]] constexpr bool valid_ndbc_column_menu() noexcept {
  const auto& order = core::ndbc::default_column_order;
  const auto once = [](const auto& value, auto projection) {
    return std::ranges::count(ndbc_column_menu, value, projection) == 1;
  };
  return std::ranges::equal(order.begin(), order.end(),
                            ndbc_column_menu.begin(),
                            ndbc_column_menu.begin() + order.size(), {}, {},
                            &NdbcColumnRow::column) and
         std::ranges::all_of(ndbc_column_menu, [&](const NdbcColumnRow& row) {
           return not row.label.empty() and
                  once(row.label, &NdbcColumnRow::label) and
                  once(row.column, &NdbcColumnRow::column);
         });
}
static_assert(valid_ndbc_column_menu());

}  // namespace detail

}  // namespace mov::view
