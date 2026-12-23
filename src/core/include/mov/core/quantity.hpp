// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/core/ascii.hpp"
#include "mov/core/detail/core_key.hpp"
#include "mov/core/enum_table.hpp"
#include "mov/core/units.hpp"

namespace mov::core {

/// The quantity registry (station-netcdf.md section 6): the variables the
/// providers and model readers produce. A series whose quantity is not here
/// uses GenericQuantity.
enum class Quantity : std::uint8_t {
  water_level,
  water_level_prediction,
  air_temperature,
  water_temperature,
  dew_point,
  wind_speed,
  wind_direction,
  wind_gust,
  wind_u,
  wind_v,
  air_pressure,
  relative_humidity,
  conductivity,
  visibility,
  current_u,
  current_v,
  wave_height,
  wave_period_dominant,
  wave_period_average,
  wave_direction,
  discharge,
  salinity,
  /// Derived: observed minus predicted (residual). It has no CF standard name,
  /// no fixed unit (it takes the unit of its operands) and never carries a
  /// datum, so it cannot be shifted.
  difference,
};

/// A quantity outside the registry: SN's `value` (unknown quantity) and the
/// tokens of foreign or future files. Default-constructed it is `value()`.
/// Otherwise only `parse` builds one.
///
/// operator== compares the token and the standard name, so the type is
/// regular. Two quantities with the same token but different standard names
/// are different values yet name the same variable; anything that must be
/// unique per variable (a StationTable schema) keys on token(), not on
/// ==.
class GenericQuantity {
 public:
  /// The designated input of parse: the two strings cannot be swapped by
  /// position.
  struct Spec {
    std::string_view token;
    std::string_view standard_name;
  };

  GenericQuantity() : GenericQuantity{"value", ""} {}

  /// Core only (detail/core_key.hpp): a token the caller has proven valid
  /// and not a registry token, with no standard name (usgs::quantity_of).
  GenericQuantity(const detail::CoreKey& /*key*/, std::string token)
      : GenericQuantity{std::move(token), ""} {}

  /// Token "value", no standard name; the same as a default GenericQuantity.
  [[nodiscard]] static GenericQuantity value() { return GenericQuantity{}; }

  /// spec.token must match [A-Za-z][A-Za-z0-9_]* and must not be a registry
  /// token (nullopt otherwise; the caller then uses the registry entry).
  /// spec.standard_name is kept as given and may be empty.
  [[nodiscard]] static std::optional<GenericQuantity> parse(Spec spec);

  [[nodiscard]] constexpr std::string_view token() const& noexcept {
    return token_;
  }
  std::string_view token() const&& = delete;
  [[nodiscard]] constexpr std::string_view standard_name() const& noexcept {
    return standard_name_;
  }
  std::string_view standard_name() const&& = delete;

  friend bool operator==(const GenericQuantity&,
                         const GenericQuantity&) = default;

 private:
  GenericQuantity(std::string token, std::string standard_name)
      : token_{std::move(token)}, standard_name_{std::move(standard_name)} {}

  std::string token_;
  std::string standard_name_;
};

/// Either kind of quantity. Default-constructed it is the generic `value`
/// quantity (the unknown one), never a registry entry.
using QuantityId = std::variant<GenericQuantity, Quantity>;

/// The registry row of a quantity.
struct QuantityInfo {
  std::string_view token;
  /// Empty for `difference`: it has no CF standard name.
  std::string_view standard_name;
  std::string_view long_name;
  /// Units the writers store, as netCDF text; parse_unit turns it into a Unit.
  /// Empty for `difference`, which keeps the unit of its operands.
  std::string_view canonical_unit;
  friend constexpr bool operator==(const QuantityInfo&,
                                   const QuantityInfo&) = default;
};

namespace detail {

inline constexpr std::array<QuantityInfo, 23> quantity_registry{{
    {.token = "water_level",
     .standard_name = "water_surface_height_above_reference_datum",
     .long_name = "Water level",
     .canonical_unit = "m"},
    {.token = "water_level_prediction",
     .standard_name = "water_surface_height_above_reference_datum",
     .long_name = "Predicted water level",
     .canonical_unit = "m"},
    {.token = "air_temperature",
     .standard_name = "air_temperature",
     .long_name = "Air temperature",
     .canonical_unit = "degC"},
    {.token = "water_temperature",
     .standard_name = "sea_water_temperature",
     .long_name = "Water temperature",
     .canonical_unit = "degC"},
    {.token = "dew_point",
     .standard_name = "dew_point_temperature",
     .long_name = "Dew point temperature",
     .canonical_unit = "degC"},
    {.token = "wind_speed",
     .standard_name = "wind_speed",
     .long_name = "Wind speed",
     .canonical_unit = "m s-1"},
    {.token = "wind_direction",
     .standard_name = "wind_from_direction",
     .long_name = "Wind direction (from)",
     .canonical_unit = "degree"},
    {.token = "wind_gust",
     .standard_name = "wind_speed_of_gust",
     .long_name = "Wind gust speed",
     .canonical_unit = "m s-1"},
    {.token = "wind_u",
     .standard_name = "eastward_wind",
     .long_name = "Eastward wind",
     .canonical_unit = "m s-1"},
    {.token = "wind_v",
     .standard_name = "northward_wind",
     .long_name = "Northward wind",
     .canonical_unit = "m s-1"},
    {.token = "air_pressure",
     .standard_name = "air_pressure",
     .long_name = "Air pressure",
     .canonical_unit = "hPa"},
    {.token = "relative_humidity",
     .standard_name = "relative_humidity",
     .long_name = "Relative humidity",
     .canonical_unit = "percent"},
    {.token = "conductivity",
     .standard_name = "sea_water_electrical_conductivity",
     .long_name = "Conductivity",
     .canonical_unit = "S m-1"},
    {.token = "visibility",
     .standard_name = "visibility_in_air",
     .long_name = "Visibility",
     .canonical_unit = "m"},
    {.token = "current_u",
     .standard_name = "eastward_sea_water_velocity",
     .long_name = "Eastward current",
     .canonical_unit = "m s-1"},
    {.token = "current_v",
     .standard_name = "northward_sea_water_velocity",
     .long_name = "Northward current",
     .canonical_unit = "m s-1"},
    {.token = "wave_height",
     .standard_name = "sea_surface_wave_significant_height",
     .long_name = "Significant wave height",
     .canonical_unit = "m"},
    {.token = "wave_period_dominant",
     .standard_name =
         "sea_surface_wave_period_at_variance_spectral_density_maximum",
     .long_name = "Dominant wave period",
     .canonical_unit = "s"},
    {.token = "wave_period_average",
     .standard_name = "sea_surface_wave_mean_period",
     .long_name = "Average wave period",
     .canonical_unit = "s"},
    {.token = "wave_direction",
     .standard_name = "sea_surface_wave_from_direction",
     .long_name = "Wave direction (from)",
     .canonical_unit = "degree"},
    {.token = "discharge",
     .standard_name = "water_volume_transport_in_river_channel",
     .long_name = "River discharge",
     .canonical_unit = "m3 s-1"},
    {.token = "salinity",
     .standard_name = "sea_water_practical_salinity",
     .long_name = "Salinity",
     .canonical_unit = "1"},
    {.token = "difference",
     .standard_name = "",
     .long_name = "Difference",
     .canonical_unit = ""},
}};
static_assert(quantity_registry.size() ==
                  static_cast<std::size_t>(Quantity::difference) + 1,
              "one registry row per Quantity, in enumerator order");

}  // namespace detail

/// The registry row, indexed by the enumerator.
[[nodiscard]] constexpr QuantityInfo info(Quantity q) noexcept {
  return detail::quantity_registry[static_cast<std::size_t>(q)];
}

/// The quantity with exactly this token (case-sensitive), or nullopt.
[[nodiscard]] constexpr std::optional<Quantity> parse_quantity_token(
    std::string_view token) noexcept {
  const auto it = std::ranges::find_if(
      detail::quantity_registry,
      [token](const QuantityInfo& row) { return row.token == token; });
  if (it == detail::quantity_registry.end()) {
    return std::nullopt;
  }
  return static_cast<Quantity>(it - detail::quantity_registry.begin());
}

/// The registry quantity whose CF standard name is exactly `standard_name`,
/// searching the registry in its order after `after` (from the start without
/// it); nullopt when there is none. Two quantities share a standard name
/// (`water_level` and `water_level_prediction`): the first search finds the
/// first, the search after it the second. `difference` has none.
[[nodiscard]] constexpr std::optional<Quantity> quantity_for_standard_name(
    std::string_view standard_name,
    std::optional<Quantity> after = std::nullopt) noexcept {
  if (standard_name.empty()) {
    return std::nullopt;
  }
  const std::size_t first =
      after ? static_cast<std::size_t>(*after) + 1 : std::size_t{0};
  const auto& registry = detail::quantity_registry;
  assert(first <= registry.size());  // `after` is a valid Quantity
  const auto found = std::ranges::find(
      registry.begin() + static_cast<std::ptrdiff_t>(first), registry.end(),
      standard_name, &QuantityInfo::standard_name);
  if (found == registry.end()) {
    return std::nullopt;
  }
  return static_cast<Quantity>(found - registry.begin());
}

/// The token of a registry quantity.
[[nodiscard]] constexpr std::string_view token(Quantity q) noexcept {
  return info(q).token;
}

static_assert(std::variant_size_v<QuantityId> == 2,
              "token, datum_applicable and axis_quantity must handle every "
              "alternative");

/// The token of either alternative. A GenericQuantity's token is a view into
/// it, so a temporary QuantityId is rejected.
[[nodiscard]] constexpr std::string_view token(const QuantityId& q) noexcept {
  if (const Quantity* registry = std::get_if<Quantity>(&q)) {
    return token(*registry);
  }
  const GenericQuantity* generic = std::get_if<GenericQuantity>(&q);
  return generic != nullptr ? generic->token() : std::string_view{};
}
std::string_view token(QuantityId&&) = delete;

/// THE datum predicate: only water_level, water_level_prediction and
/// generic quantities (legacy files put a datum on `value`) can carry a
/// vertical datum.
[[nodiscard]] constexpr bool datum_applicable(Quantity q) noexcept {
  return q == Quantity::water_level or q == Quantity::water_level_prediction;
}
[[nodiscard]] constexpr bool datum_applicable(const QuantityId& q) noexcept {
  const Quantity* registry = std::get_if<Quantity>(&q);
  return registry == nullptr or datum_applicable(*registry);
}

namespace detail {

struct QuantityAxis {
  Quantity quantity;
  Quantity axis;
};

// One row per quantity, in enumerator order (checked below), so a new
// quantity does not compile until its axis is chosen.
inline constexpr std::array<QuantityAxis, quantity_registry.size()>
    quantity_axes{{
        {.quantity = Quantity::water_level, .axis = Quantity::water_level},
        {.quantity = Quantity::water_level_prediction,
         .axis = Quantity::water_level},
        {.quantity = Quantity::air_temperature,
         .axis = Quantity::air_temperature},
        {.quantity = Quantity::water_temperature,
         .axis = Quantity::water_temperature},
        {.quantity = Quantity::dew_point, .axis = Quantity::dew_point},
        {.quantity = Quantity::wind_speed, .axis = Quantity::wind_speed},
        {.quantity = Quantity::wind_direction,
         .axis = Quantity::wind_direction},
        {.quantity = Quantity::wind_gust, .axis = Quantity::wind_speed},
        {.quantity = Quantity::wind_u, .axis = Quantity::wind_u},
        {.quantity = Quantity::wind_v, .axis = Quantity::wind_v},
        {.quantity = Quantity::air_pressure, .axis = Quantity::air_pressure},
        {.quantity = Quantity::relative_humidity,
         .axis = Quantity::relative_humidity},
        {.quantity = Quantity::conductivity, .axis = Quantity::conductivity},
        {.quantity = Quantity::visibility, .axis = Quantity::visibility},
        {.quantity = Quantity::current_u, .axis = Quantity::current_u},
        {.quantity = Quantity::current_v, .axis = Quantity::current_v},
        {.quantity = Quantity::wave_height, .axis = Quantity::wave_height},
        {.quantity = Quantity::wave_period_dominant,
         .axis = Quantity::wave_period_dominant},
        {.quantity = Quantity::wave_period_average,
         .axis = Quantity::wave_period_average},
        {.quantity = Quantity::wave_direction,
         .axis = Quantity::wave_direction},
        {.quantity = Quantity::discharge, .axis = Quantity::discharge},
        {.quantity = Quantity::salinity, .axis = Quantity::salinity},
        {.quantity = Quantity::difference, .axis = Quantity::difference},
    }};
static_assert(indexed_by_enumerator(quantity_axes, &QuantityAxis::quantity),
              "one quantity_axes row per Quantity, in enumerator order");

}  // namespace detail

/// The quantity whose chart axis `q` is drawn on: a prediction's is its
/// observed quantity's and a gust's is its wind speed's; every other
/// quantity has its own. Two quantities with one axis measure the same
/// thing in the same units, so their values compare on it. That does not
/// make them a residual pair: core::residual has its own, narrower rule.
[[nodiscard]] constexpr Quantity axis_quantity(Quantity q) noexcept {
  return detail::quantity_axes[static_cast<std::size_t>(q)].axis;
}

/// The same for either alternative: a generic quantity has its own axis.
[[nodiscard]] QuantityId axis_quantity(const QuantityId& q);

namespace detail {

/// An axis is its own axis, and it has the unit and the datum rule of every
/// quantity drawn on it.
[[nodiscard]] constexpr bool axis_quantities_agree() noexcept {
  return std::ranges::all_of(
      std::views::iota(std::size_t{0}, quantity_registry.size()),
      [](std::size_t i) {
        const auto q = static_cast<Quantity>(i);
        const Quantity axis = axis_quantity(q);
        return axis_quantity(axis) == axis and
               info(axis).canonical_unit == info(q).canonical_unit and
               datum_applicable(axis) == datum_applicable(q);
      });
}
static_assert(axis_quantities_agree());

}  // namespace detail

static_assert(
    std::ranges::none_of(detail::quantity_registry,
                         [](const QuantityInfo& row) {
                           return row.token != "difference" and
                                  ascii::trim(row.canonical_unit).empty();
                         }),
    "canonical_unit relies on non-blank registry units, except `difference`");

/// The unit the writers store for a registry quantity: parse_unit of
/// info(q).canonical_unit. nullopt for `difference`, which has no fixed unit.
[[nodiscard]] std::optional<Unit> canonical_unit(Quantity q);

/// Whether an OtherUnit is one of the registry's own units (percent, degree,
/// s, 1): the canonical units of the registry that are not in a unit
/// family. Readers warn `unrecognized_unit` for any other OtherUnit. The set
/// is derived from the registry, so it cannot drift from it.
[[nodiscard]] constexpr bool is_canonical_other(
    const OtherUnit& unit) noexcept {
  return std::ranges::any_of(detail::quantity_registry,
                             [&unit](const QuantityInfo& row) {
                               return not row.canonical_unit.empty() and
                                      row.canonical_unit == unit.symbol();
                             });
}

}  // namespace mov::core
