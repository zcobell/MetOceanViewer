// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <ranges>
#include <string_view>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/enum_table.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/menu_rows.hpp"

/// The Details bar's CO-OPS menus (docs/gui-design.md section 4.7): every
/// product row and every datum row they can show, and the rows a station
/// offers.
namespace mov::view {

/// The CO-OPS product menu's groups, as their headings read.
inline constexpr std::string_view coops_water_level_group = "Water level";
inline constexpr std::string_view coops_met_group = "Meteorological";
inline constexpr std::string_view coops_ocean_group = "Oceanographic";

/// When CO-OPS publishes a product's observations.
enum class Published : std::uint8_t {
  at_once,
  /// Only once verified, weeks later: `hourly_height` (docs/provider-apis.md
  /// section 2.2; on 2026-12-23 it ended on 2026-11-30).
  once_verified,
};

/// One row of the CO-OPS product menu: its label, its group, and the
/// product it picks (without a datum: the datum has its own menu), and when
/// that product's observations are published.
struct CoopsProductRow {
  std::string_view label;
  std::string_view group;
  core::coops::ProductChoice choice;
  Published published = Published::at_once;
  friend constexpr bool operator==(const CoopsProductRow&,
                                   const CoopsProductRow&) = default;
};

namespace detail {

[[nodiscard]] constexpr CoopsProductRow met_row(
    std::string_view label, std::string_view group,
    core::coops::Met product) noexcept {
  return {.label = label,
          .group = group,
          .choice = core::coops::Meteorological{
              .product = product,
              .interval = core::coops::MetInterval::six_minute}};
}

}  // namespace detail

/// Every row, in menu order, by group: water level (observed against
/// predicted, plain "Water level" as the Details bar's Parameter field
/// shows it whole at the card's width; then observed only, predicted only
/// and air gap, the water surface's distance below a bridge), meteorological
/// (wind, air pressure, air temperature, humidity, visibility) and
/// oceanographic (water temperature, conductivity, salinity), the met products
/// at 6 minutes. Every choice of core::coops::default_product_order has a row,
/// so a station's default product is always one the menu shows.
inline constexpr auto coops_product_menu = std::to_array<CoopsProductRow>({
    {.label = "Water level",
     .group = coops_water_level_group,
     .choice =
         core::coops::ObservedVsPredicted{
             .grid = core::coops::PairedGrid::six_minute}},
    {.label = "Water level, hourly",
     .group = coops_water_level_group,
     .choice =
         core::coops::ObservedVsPredicted{.grid =
                                              core::coops::PairedGrid::hourly},
     .published = Published::once_verified},
    {.label = "Observed only, 6 min",
     .group = coops_water_level_group,
     .choice =
         core::coops::ObservedLevel{.series =
                                        core::coops::Observed::six_minute}},
    {.label = "Observed only, hourly",
     .group = coops_water_level_group,
     .choice =
         core::coops::ObservedLevel{.series = core::coops::Observed::hourly},
     .published = Published::once_verified},
    {.label = "Observed only, 1 min",
     .group = coops_water_level_group,
     .choice =
         core::coops::ObservedLevel{.series =
                                        core::coops::Observed::one_minute}},
    {.label = "Predicted only, 6 min",
     .group = coops_water_level_group,
     .choice =
         core::coops::PredictedLevel{.interval =
                                         core::coops::PredictionInterval::six}},
    {.label = "Predicted only, hourly",
     .group = coops_water_level_group,
     .choice =
         core::coops::PredictedLevel{
             .interval = core::coops::PredictionInterval::sixty}},
    {.label = "Air gap",
     .group = coops_water_level_group,
     .choice = core::coops::AirGap{}},
    detail::met_row("Wind", coops_met_group, core::coops::Met::wind),
    detail::met_row("Air pressure", coops_met_group,
                    core::coops::Met::air_pressure),
    detail::met_row("Air temperature", coops_met_group,
                    core::coops::Met::air_temperature),
    detail::met_row("Humidity", coops_met_group, core::coops::Met::humidity),
    detail::met_row("Visibility", coops_met_group,
                    core::coops::Met::visibility),
    detail::met_row("Water temperature", coops_ocean_group,
                    core::coops::Met::water_temperature),
    detail::met_row("Conductivity", coops_ocean_group,
                    core::coops::Met::conductivity),
    detail::met_row("Salinity", coops_ocean_group, core::coops::Met::salinity),
});

namespace detail {

[[nodiscard]] constexpr bool valid_coops_product_menu() noexcept {
  const auto once = [](const auto& value, auto projection) {
    return std::ranges::count(coops_product_menu, value, projection) == 1;
  };
  return groups_contiguous(coops_product_menu, &CoopsProductRow::group) and
         std::ranges::all_of(
             coops_product_menu,
             [&](const CoopsProductRow& row) {
               return not row.label.empty() and not row.group.empty() and
                      once(row.label, &CoopsProductRow::label) and
                      once(row.choice, &CoopsProductRow::choice);
             }) and
         std::ranges::all_of(core::coops::default_product_order,
                             [&](const core::coops::ProductChoice& choice) {
                               return once(choice, &CoopsProductRow::choice);
                             });
}
static_assert(valid_coops_product_menu());

}  // namespace detail

/// Whether the station offers a row's product at some datum: the
/// datum-free core::offered. The datum menu lists only datums the station
/// serves, so the row is offered at each of them.
[[nodiscard]] constexpr bool offers(
    const core::Capabilities<core::provider::Coops>& caps,
    const CoopsProductRow& row) noexcept {
  return core::offered(caps, row.choice).has_value();
}

/// The rows of coops_product_menu the station offers, in menu order. Empty
/// exactly for a station without a station type (core::station_types),
/// which is never on the map.
[[nodiscard]] constexpr std::vector<CoopsProductRow> offered_rows(
    const core::Capabilities<core::provider::Coops>& caps) {
  return core::to_vector(
      coops_product_menu |
      std::views::filter(
          [&caps](const CoopsProductRow& row) { return offers(caps, row); }));
}

/// The CO-OPS datum menu's groups, as their headings read.
inline constexpr std::string_view coops_tidal_datum_group = "Tidal";
inline constexpr std::string_view coops_fixed_datum_group =
    "Geodetic and station";

/// One row of the CO-OPS datum menu: the datum, its token, its name and
/// its group.
struct CoopsDatumRow {
  core::coops::Datum datum;
  /// The core token: "MLLW", "NAVD88", "STND".
  std::string_view label;
  /// What the token stands for: "Mean lower low water".
  std::string_view detail;
  /// Tidal (from the station's tides) or geodetic and station.
  std::string_view group;
  friend constexpr bool operator==(const CoopsDatumRow&,
                                   const CoopsDatumRow&) = default;
};

namespace detail {

[[nodiscard]] constexpr CoopsDatumRow datum_row(
    core::coops::Datum datum, std::string_view detail,
    std::string_view group = coops_tidal_datum_group) noexcept {
  return {.datum = datum,
          .label = core::to_string(core::coops::to_vertical(datum)),
          .detail = detail,
          .group = group};
}

}  // namespace detail

/// Every datum row, one per core::coops::Datum in enumerator order: the
/// tidal datums from high to low, then NAVD88, the station datum and
/// IGLD85.
inline constexpr std::array coops_datum_menu{
    detail::datum_row(core::coops::Datum::mhhw, "Mean higher high water"),
    detail::datum_row(core::coops::Datum::mhw, "Mean high water"),
    detail::datum_row(core::coops::Datum::mtl, "Mean tide level"),
    detail::datum_row(core::coops::Datum::msl, "Mean sea level"),
    detail::datum_row(core::coops::Datum::mlw, "Mean low water"),
    detail::datum_row(core::coops::Datum::mllw, "Mean lower low water"),
    detail::datum_row(core::coops::Datum::navd88,
                      "North American Vertical Datum of 1988",
                      coops_fixed_datum_group),
    detail::datum_row(core::coops::Datum::stnd, "Station datum",
                      coops_fixed_datum_group),
    detail::datum_row(core::coops::Datum::igld85,
                      "International Great Lakes Datum of 1985",
                      coops_fixed_datum_group),
};
static_assert(coops_datum_menu.size() == core::coops::every_datum.size() and
              core::indexed_by_enumerator(coops_datum_menu,
                                          &CoopsDatumRow::datum) and
              groups_contiguous(coops_datum_menu, &CoopsDatumRow::group));

/// The datum rows the station serves (core::serves; decision 32), in menu
/// order. Never empty: a station serves STND or MSL.
[[nodiscard]] constexpr std::vector<CoopsDatumRow> served_datum_rows(
    const core::Capabilities<core::provider::Coops>& caps) {
  return core::to_vector(coops_datum_menu |
                         std::views::filter([&caps](const CoopsDatumRow& row) {
                           return core::serves(caps, row.datum);
                         }));
}

}  // namespace mov::view
