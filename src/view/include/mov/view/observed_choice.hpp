// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <optional>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/type_list.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/query_state.hpp"

/// What is asked of a gauge that a run is compared with (docs/phase6-design.md
/// section 3.4): for a network, a quantity and a time, the product, the
/// parameter or the column, and the datum. Each network has its row, an
/// ObservedOf<P>.
namespace mov::view {

/// The time that a gauge is asked for.
struct TimeAsked {
  /// nullopt: whatever the gauge has.
  std::optional<core::TimeRange> range;
  /// When the network's catalog was made (io::CatalogHeader::generated). A
  /// series that still reports has a last day there too, about that one.
  core::Time listed;
};

/// It has none, or the catalog does not list it.
struct NotOffered {
  friend constexpr bool operator==(NotOffered, NotOffered) = default;
};
/// It has the quantity, and nothing of it at the time asked for.
struct NotThen {
  /// Of its series, the days of the one that comes nearest to that time;
  /// without a last day where it still reports.
  core::ValidRange days;
  friend constexpr bool operator==(const NotThen&, const NotThen&) = default;
};
/// It has it. Where the catalog cannot tell (ObservedOf::catalog_knows), it
/// may.
struct Offered {
  friend constexpr bool operator==(Offered, Offered) = default;
};
/// What a network's catalog says of a gauge, a quantity and a time.
using Offer = std::variant<NotOffered, NotThen, Offered>;

/// The datum of a run, where a gauge can be asked for it: one that means the
/// same at another station. So never STND, a station's own zero.
class RunDatum {
 public:
  /// nullopt for a datum that means something at its own station only.
  [[nodiscard]] static constexpr std::optional<RunDatum> of(
      core::VerticalDatum datum) noexcept {
    return core::comparable_across_stations(datum)
               ? std::optional{RunDatum{datum}}
               : std::nullopt;
  }
  [[nodiscard]] constexpr core::VerticalDatum value() const noexcept {
    return datum_;
  }
  friend constexpr bool operator==(RunDatum, RunDatum) = default;

 private:
  explicit constexpr RunDatum(core::VerticalDatum datum) noexcept
      : datum_{datum} {}

  core::VerticalDatum datum_;
};

/// The datum that a gauge is asked for, the first that it serves: the one the
/// user picked, the runs', its default.
struct WantedDatum {
  /// The one that the user picked last at a CO-OPS station (decision 153). No
  /// other network keeps one.
  std::optional<core::coops::Datum> picked{};
  /// Of the runs beside the gauge (decision 133), in their order.
  std::vector<RunDatum> runs{};
  friend bool operator==(const WantedDatum&, const WantedDatum&) = default;
};

/// What to ask of a gauge.
struct ObservedChoice {
  MemberChoice first;
  /// To be asked when the answer to `first` is that there is no data, and not
  /// after a request that failed. So far only of CO-OPS: its six-minute water
  /// levels begin in the mid-1990s, at another date for each station, which
  /// NOAA states nowhere (docs/provider-apis.md section 2.1); hourly heights go
  /// back further.
  std::optional<MemberChoice> if_none{};
  friend bool operator==(const ObservedChoice&,
                         const ObservedChoice&) = default;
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

/// A network's row (docs/adding-a-network.md); there is none for a network that
/// is not specialized.
/// - catalog_knows: whether an entry says which quantities its gauge has. Where
///   it does not, a gauge that offers one is asked after those that have it.
/// - has: whether the network has a product, parameter or column for a
/// quantity.
/// - offer: whether a gauge has it, and at the time.
/// - has_datum: whether the gauge has the quantity on a run's datum at the
/// time.
///   By this one a gauge goes before a nearer one, and the datum is chosen that
///   it is asked for.
/// - choice: what to ask of the gauge; nullopt exactly where the offer is
///   NotOffered. What is NotThen is asked for all the same: the user chose it.
template <io::CatalogProvider P>
struct ObservedOf;

/// An entry names the products and gives no dates: the time decides nothing.
template <>
struct ObservedOf<core::provider::Coops> {
  static constexpr bool catalog_knows = true;
  [[nodiscard]] static constexpr bool has(core::Quantity quantity) noexcept {
    return std::ranges::contains(coops_observed_table, quantity,
                                 &CoopsObservedRow::quantity);
  }
  [[nodiscard]] static Offer offer(
      const core::Capabilities<core::provider::Coops>& caps,
      core::Quantity quantity, const TimeAsked& time);
  [[nodiscard]] static bool has_datum(
      const core::Capabilities<core::provider::Coops>& caps,
      core::Quantity quantity, const TimeAsked& time, RunDatum datum);
  [[nodiscard]] static std::optional<ObservedChoice> choice(
      const io::CatalogEntry<core::provider::Coops>& gauge,
      core::Quantity quantity, const TimeAsked& time,
      const WantedDatum& wanted);
};

/// A parameter is of a quantity, and of a datum if it is a height
/// (core::usgs::registry_quantity). They are those that the catalog lists, in
/// the order in which a selected site is asked for them, and the entry dates
/// each series. A parameter, and of its sublocations the one, is asked for that
/// has a series at the time (core::usgs::sub_range). A series whose last day is
/// at most core::usgs_current_within before the catalog's counts as reporting
/// still: a gauge that is silent for a few weeks comes back, and to ask one
/// that did not costs a request, where to pass over it would go unnoticed.
template <>
struct ObservedOf<core::provider::Usgs> {
  static constexpr bool catalog_knows = true;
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
      core::Quantity quantity, const TimeAsked& time);
  [[nodiscard]] static bool has_datum(
      const core::Capabilities<core::provider::Usgs>& caps,
      core::Quantity quantity, const TimeAsked& time, RunDatum datum);
  [[nodiscard]] static std::optional<ObservedChoice> choice(
      const io::CatalogEntry<core::provider::Usgs>& gauge,
      core::Quantity quantity, const TimeAsked& time,
      const WantedDatum& wanted);
};

/// Every column comes in one request, on the datum it has.
template <>
struct ObservedOf<core::provider::Ndbc> {
  static constexpr bool catalog_knows = false;
  [[nodiscard]] static constexpr bool has(core::Quantity quantity) noexcept {
    return std::ranges::contains(ndbc_column_menu, quantity,
                                 &NdbcColumnRow::quantity);
  }
  [[nodiscard]] static Offer offer(
      const core::Capabilities<core::provider::Ndbc>& caps,
      core::Quantity quantity, const TimeAsked& time);
  [[nodiscard]] static bool has_datum(
      const core::Capabilities<core::provider::Ndbc>& caps,
      core::Quantity quantity, const TimeAsked& time, RunDatum datum);
  [[nodiscard]] static std::optional<ObservedChoice> choice(
      const io::CatalogEntry<core::provider::Ndbc>& gauge,
      core::Quantity quantity, const TimeAsked& time,
      const WantedDatum& wanted);
};

/// A network that has its row.
template <class P>
concept Observed =
    requires(const io::CatalogEntry<P>& gauge, core::Quantity quantity,
             const TimeAsked& time, const WantedDatum& wanted, RunDatum datum) {
      { ObservedOf<P>::catalog_knows } -> std::same_as<const bool&>;
      { ObservedOf<P>::has(quantity) } -> std::same_as<bool>;
      {
        ObservedOf<P>::offer(gauge.caps, quantity, time)
      } -> std::same_as<Offer>;
      {
        ObservedOf<P>::has_datum(gauge.caps, quantity, time, datum)
      } -> std::same_as<bool>;
      {
        ObservedOf<P>::choice(gauge, quantity, time, wanted)
      } -> std::same_as<std::optional<ObservedChoice>>;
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

}  // namespace mov::view
