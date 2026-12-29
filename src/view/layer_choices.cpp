// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/layer_choices.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/filter_map.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/units.hpp"

namespace mov::view {

namespace {

constexpr std::size_t quantity_count =
    static_cast<std::size_t>(core::Quantity::difference);

/// Every quantity before `difference`, the registry's last.
constexpr std::array<core::Quantity, quantity_count> quantities = [] {
  std::array<core::Quantity, quantity_count> all{};
  std::ranges::transform(
      std::views::iota(std::size_t{0}, quantity_count), all.begin(),
      [](std::size_t i) { return static_cast<core::Quantity>(i); });
  return all;
}();

/// Distances: units of length that no height is in.
constexpr std::array distances{core::LengthUnit::kilometer,
                               core::LengthUnit::statute_mile,
                               core::LengthUnit::nautical_mile};

/// The units offered, as parse_unit reads them.
constexpr auto unit_names = std::to_array<std::string_view>(
    {"m",     "ft",     "in",      "km",   "mi",    "nmi", "m/s",
     "ft/s",  "kt",     "mph",     "km/h", "hPa",   "mb",  "Pa",
     "degC",  "degF",   "K",       "m3/s", "ft3/s", "S/m", "mS/cm",
     "uS/cm", "degree", "percent", "s",    "1"});

[[nodiscard]] bool is_distance(const core::Unit& unit) {
  const auto* const length = std::get_if<core::LengthUnit>(&unit);
  return length != nullptr and std::ranges::contains(distances, *length);
}

}  // namespace

std::span<const core::Quantity> quantity_choices() { return quantities; }

std::vector<core::Unit> unit_choices(const core::QuantityId& quantity) {
  const bool far = quantity == core::QuantityId{core::Quantity::visibility};
  return core::filter_map(
      unit_names, [&](std::string_view name) -> std::optional<core::Unit> {
        const std::optional<core::Unit> unit = core::parse_unit(name);
        return unit and core::unit_fits(quantity, *unit) and
                       (far or not is_distance(*unit))
                   ? unit
                   : std::nullopt;
      });
}

}  // namespace mov::view
