// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstdint>
#include <optional>

#include "mov/core/datum.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/type_list.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/query_state.hpp"

/// What is asked of a gauge that a run is compared with (docs/phase6-design.md
/// section 3.4): for a network and a quantity, the product, the parameter or
/// the column, and the datum. Each network has its row, an ObservedOf<P>.
namespace mov::view {

/// What a network's catalog says of a gauge and a quantity.
enum class Offer : std::uint8_t {
  no,     ///< it has none, or the catalog does not list it
  maybe,  ///< the catalog cannot tell: an NDBC entry names no column
  yes,
};

/// The datum that a gauge is asked for, the first that it serves: the one the
/// user picked, the run's, its default.
struct WantedDatum {
  /// The one that the user picked last at a CO-OPS station (decision 153). No
  /// other network keeps one.
  std::optional<core::coops::Datum> picked{};
  /// The run's (decision 133): datum_to_follow.
  std::optional<core::VerticalDatum> run{};
  friend bool operator==(const WantedDatum&, const WantedDatum&) = default;
};

/// A CO-OPS product that has observations of a quantity.
struct CoopsObservedRow {
  core::Quantity quantity;
  core::coops::ProductChoice product;
};

namespace detail {

[[nodiscard]] constexpr CoopsObservedRow met_observed(
    core::Quantity quantity, core::coops::Met product) noexcept {
  return {.quantity = quantity,
          .product = core::coops::Meteorological{
              .product = product,
              .interval = core::coops::MetInterval::six_minute}};
}

}  // namespace detail

/// The CO-OPS products by quantity; of a quantity's rows the first that the
/// station offers is asked for. The levels are in the order of
/// core::coops::default_product_order, so a gauge is asked for the same whether
/// the user chooses it or a run beside it.
///
/// Whether a run of tides alone is compared with NOAA's predictions is not
/// decided. It would be one more row: a core::coops::PredictedLevel.
inline constexpr auto coops_observed_table = std::to_array<CoopsObservedRow>({
    {.quantity = core::Quantity::water_level,
     .product =
         core::coops::ObservedVsPredicted{
             .grid = core::coops::PairedGrid::six_minute}},
    {.quantity = core::Quantity::water_level,
     .product =
         core::coops::ObservedVsPredicted{.grid =
                                              core::coops::PairedGrid::hourly}},
    {.quantity = core::Quantity::water_level,
     .product =
         core::coops::ObservedLevel{.series =
                                        core::coops::Observed::six_minute}},
    {.quantity = core::Quantity::water_level,
     .product =
         core::coops::ObservedLevel{.series = core::coops::Observed::hourly}},
    {.quantity = core::Quantity::water_level,
     .product =
         core::coops::ObservedLevel{.series =
                                        core::coops::Observed::one_minute}},
    detail::met_observed(core::Quantity::wind_speed, core::coops::Met::wind),
    detail::met_observed(core::Quantity::wind_direction,
                         core::coops::Met::wind),
    detail::met_observed(core::Quantity::wind_gust, core::coops::Met::wind),
    detail::met_observed(core::Quantity::air_pressure,
                         core::coops::Met::air_pressure),
    detail::met_observed(core::Quantity::air_temperature,
                         core::coops::Met::air_temperature),
    detail::met_observed(core::Quantity::water_temperature,
                         core::coops::Met::water_temperature),
    detail::met_observed(core::Quantity::relative_humidity,
                         core::coops::Met::humidity),
    detail::met_observed(core::Quantity::conductivity,
                         core::coops::Met::conductivity),
    detail::met_observed(core::Quantity::salinity, core::coops::Met::salinity),
    detail::met_observed(core::Quantity::visibility,
                         core::coops::Met::visibility),
});
static_assert(std::ranges::all_of(coops_observed_table,
                                  [](const CoopsObservedRow& row) {
                                    return std::ranges::contains(
                                        coops_product_menu, row.product,
                                        &CoopsProductRow::choice);
                                  }),
              "each product is one of the menu's");

/// A network's row: whether it has a product, parameter or column for a
/// quantity at all, whether a gauge offers it, and what to ask of the gauge.
/// There is none for a network that is not specialized
/// (docs/adding-a-network.md).
template <io::CatalogProvider P>
struct ObservedOf;

template <>
struct ObservedOf<core::provider::Coops> {
  [[nodiscard]] static constexpr bool has(core::Quantity quantity) noexcept {
    return std::ranges::contains(coops_observed_table, quantity,
                                 &CoopsObservedRow::quantity);
  }
  [[nodiscard]] static Offer offer(
      const core::Capabilities<core::provider::Coops>& caps,
      core::Quantity quantity);
  [[nodiscard]] static std::optional<MemberChoice> choice(
      const io::CatalogEntry<core::provider::Coops>& gauge,
      core::Quantity quantity, const WantedDatum& wanted);
};

/// A parameter is of a quantity, and of a datum if it is a height
/// (core::usgs::registry_quantity). They are those that the catalog lists, in
/// the order in which a selected site is asked for them.
template <>
struct ObservedOf<core::provider::Usgs> {
  [[nodiscard]] static constexpr bool has(core::Quantity quantity) noexcept {
    return std::ranges::any_of(
        core::usgs::default_parameter_order,
        [quantity](const core::usgs::ParameterCode& parameter) {
          const auto mapping = core::usgs::registry_quantity(parameter);
          return mapping and mapping->quantity == quantity;
        });
  }
  [[nodiscard]] static Offer offer(
      const core::Capabilities<core::provider::Usgs>& caps,
      core::Quantity quantity);
  [[nodiscard]] static std::optional<MemberChoice> choice(
      const io::CatalogEntry<core::provider::Usgs>& gauge,
      core::Quantity quantity, const WantedDatum& wanted);
};

/// Every column comes in one request, on the datum it has.
template <>
struct ObservedOf<core::provider::Ndbc> {
  [[nodiscard]] static constexpr bool has(core::Quantity quantity) noexcept {
    return std::ranges::contains(ndbc_column_menu, quantity,
                                 &NdbcColumnRow::quantity);
  }
  [[nodiscard]] static Offer offer(
      const core::Capabilities<core::provider::Ndbc>& caps,
      core::Quantity quantity);
  [[nodiscard]] static std::optional<MemberChoice> choice(
      const io::CatalogEntry<core::provider::Ndbc>& gauge,
      core::Quantity quantity, const WantedDatum& wanted);
};

/// A network that has its row.
template <class P>
concept Observed =
    requires(const io::CatalogEntry<P>& gauge, core::Quantity quantity,
             const WantedDatum& wanted) {
      { ObservedOf<P>::has(quantity) } -> std::same_as<bool>;
      { ObservedOf<P>::offer(gauge.caps, quantity) } -> std::same_as<Offer>;
      {
        ObservedOf<P>::choice(gauge, quantity, wanted)
      } -> std::same_as<std::optional<MemberChoice>>;
    };
static_assert(core::all_of_types(io::CatalogProviders{},
                                 []<class P>() { return Observed<P>; }),
              "every network has an ObservedOf: docs/adding-a-network.md");

/// Whether a network has observations of `quantity` at all.
[[nodiscard]] constexpr bool is_observed(core::Quantity quantity) noexcept {
  return core::any_of_types(io::CatalogProviders{}, [quantity]<class P>() {
    return ObservedOf<P>::has(quantity);
  });
}

/// What to ask of `gauge` for its observations of `quantity`; nullopt exactly
/// where its Offer is `no`. A water level is asked for on the first of `wanted`
/// that the gauge serves, and the choice says whose datum that is (DatumBy).
template <io::CatalogProvider P>
[[nodiscard]] std::optional<MemberChoice> observed_choice(
    const io::CatalogEntry<P>& gauge, core::Quantity quantity,
    const WantedDatum& wanted) {
  return ObservedOf<P>::choice(gauge, quantity, wanted);
}

}  // namespace mov::view
