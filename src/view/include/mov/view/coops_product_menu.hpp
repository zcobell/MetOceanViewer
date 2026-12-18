// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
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

/// The Query tab's CO-OPS menus (docs/gui-design.md section 4.7): every
/// product row and every datum row they can show, and the rows a station
/// offers.
namespace mov::view {

/// One row of the CO-OPS product menu: its label and the product it picks
/// (without a datum: the datum has its own menu).
struct CoopsMenuRow {
  std::string_view label;
  core::coops::ProductChoice choice;
  friend constexpr bool operator==(const CoopsMenuRow&,
                                   const CoopsMenuRow&) = default;
};

namespace detail {

[[nodiscard]] constexpr CoopsMenuRow met_row(
    std::string_view label, core::coops::Met product) noexcept {
  return {.label = label,
          .choice = core::coops::Meteorological{
              .product = product,
              .interval = core::coops::MetInterval::six_minute}};
}

}  // namespace detail

/// Every row, in menu order: water level (observed against predicted,
/// observed, predicted), the met products at 6 minutes in
/// core::coops::default_product_order's order, then air gap. Every choice
/// of default_product_order has a row, so a station's default product is
/// always one the menu shows.
inline constexpr auto coops_product_menu = std::to_array<CoopsMenuRow>({
    {.label = "Observed vs predicted, 6 min",
     .choice =
         core::coops::ObservedVsPredicted{
             .grid = core::coops::PairedGrid::six_minute}},
    {.label = "Observed vs predicted, hourly",
     .choice =
         core::coops::ObservedVsPredicted{.grid =
                                              core::coops::PairedGrid::hourly}},
    {.label = "Observed water level, 6 min",
     .choice =
         core::coops::ObservedLevel{.series =
                                        core::coops::Observed::six_minute}},
    {.label = "Observed water level, hourly",
     .choice =
         core::coops::ObservedLevel{.series = core::coops::Observed::hourly}},
    {.label = "Observed water level, 1 min",
     .choice =
         core::coops::ObservedLevel{.series =
                                        core::coops::Observed::one_minute}},
    {.label = "Predicted water level, 6 min",
     .choice =
         core::coops::PredictedLevel{.interval =
                                         core::coops::PredictionInterval::six}},
    {.label = "Predicted water level, hourly",
     .choice =
         core::coops::PredictedLevel{
             .interval = core::coops::PredictionInterval::sixty}},
    detail::met_row("Wind", core::coops::Met::wind),
    detail::met_row("Air pressure", core::coops::Met::air_pressure),
    detail::met_row("Air temperature", core::coops::Met::air_temperature),
    detail::met_row("Water temperature", core::coops::Met::water_temperature),
    detail::met_row("Humidity", core::coops::Met::humidity),
    detail::met_row("Conductivity", core::coops::Met::conductivity),
    detail::met_row("Salinity", core::coops::Met::salinity),
    detail::met_row("Visibility", core::coops::Met::visibility),
    {.label = "Air gap", .choice = core::coops::AirGap{}},
});

namespace detail {

[[nodiscard]] constexpr bool valid_coops_product_menu() noexcept {
  const auto once = [](const auto& value, auto projection) {
    return std::ranges::count(coops_product_menu, value, projection) == 1;
  };
  return std::ranges::all_of(coops_product_menu,
                             [&](const CoopsMenuRow& row) {
                               return not row.label.empty() and
                                      once(row.label, &CoopsMenuRow::label) and
                                      once(row.choice, &CoopsMenuRow::choice);
                             }) and
         std::ranges::all_of(core::coops::default_product_order,
                             [&](const core::coops::ProductChoice& choice) {
                               return once(choice, &CoopsMenuRow::choice);
                             });
}
static_assert(valid_coops_product_menu());

}  // namespace detail

/// Whether the station offers a row's product at some datum: the
/// datum-free core::offered. The datum menu lists only datums the station
/// serves, so the row is offered at each of them.
[[nodiscard]] constexpr bool offers(
    const core::Capabilities<core::provider::Coops>& caps,
    const CoopsMenuRow& row) noexcept {
  return core::offered(caps, row.choice).has_value();
}

/// The rows of coops_product_menu the station offers, in menu order. Empty
/// exactly for a station without a station type (core::station_types),
/// which is never on the map.
[[nodiscard]] constexpr std::vector<CoopsMenuRow> offered_rows(
    const core::Capabilities<core::provider::Coops>& caps) {
  return core::to_vector(coops_product_menu |
                         std::views::filter([&caps](const CoopsMenuRow& row) {
                           return offers(caps, row);
                         }));
}

/// One row of the CO-OPS datum menu: the datum, its token and its name.
struct CoopsDatumRow {
  core::coops::Datum datum;
  /// The core token: "MLLW", "NAVD88", "STND".
  std::string_view label;
  /// What the token stands for: "Mean lower low water".
  std::string_view detail;
  friend constexpr bool operator==(const CoopsDatumRow&,
                                   const CoopsDatumRow&) = default;
};

namespace detail {

[[nodiscard]] constexpr CoopsDatumRow datum_row(
    core::coops::Datum datum, std::string_view detail) noexcept {
  return {.datum = datum,
          .label = core::to_string(core::coops::to_vertical(datum)),
          .detail = detail};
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
                      "North American Vertical Datum of 1988"),
    detail::datum_row(core::coops::Datum::stnd, "Station datum"),
    detail::datum_row(core::coops::Datum::igld85,
                      "International Great Lakes Datum of 1985"),
};
static_assert(coops_datum_menu.size() == core::coops::every_datum.size() and
              core::indexed_by_enumerator(coops_datum_menu,
                                          &CoopsDatumRow::datum));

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
