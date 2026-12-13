// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/unit_system.hpp"

#include <expected>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"

namespace mov::core {

namespace {

/// The canonical unit of a registry quantity; nullopt for a generic
/// quantity and for `difference`, which have none.
std::optional<Unit> registry_canonical(const QuantityId& quantity) {
  const Quantity* registry = std::get_if<Quantity>(&quantity);
  return registry != nullptr ? canonical_unit(*registry) : std::nullopt;
}

/// Two units of one family (two lengths, two temperatures, ...); an
/// OtherUnit is a family of its own.
bool same_family(const Unit& a, const Unit& b) noexcept {
  return a.index() == b.index();
}

/// The length unit a quantity takes in `units`: visibility is a distance.
LengthUnit length_for(const SystemUnits& units, const QuantityId& quantity) {
  const auto* registry = std::get_if<Quantity>(&quantity);
  return registry != nullptr and *registry == Quantity::visibility
             ? units.distance
             : units.length;
}

/// The system's unit of from's family, with `length` for lengths.
Unit system_unit(const SystemUnits& units, LengthUnit length,
                 const Unit& from) {
  return std::visit(
      Overloaded{[&](LengthUnit) -> Unit { return length; },
                 [&](SpeedUnit) -> Unit { return units.speed; },
                 [&](PressureUnit) -> Unit { return units.pressure; },
                 [&](TemperatureUnit) -> Unit { return units.temperature; },
                 [&](DischargeUnit) -> Unit { return units.discharge; },
                 [&](ConductivityUnit c) -> Unit { return c; },
                 [&](const OtherUnit& o) -> Unit { return o; }},
      from);
}

}  // namespace

std::expected<Unit, UnitError> unit_in(UnitSystem system,
                                       const QuantityId& quantity,
                                       const std::optional<Unit>& from) {
  if (not from) {
    return std::unexpected{UnitError{UnknownUnit{}}};
  }
  if (const auto canonical = registry_canonical(quantity);
      canonical and not same_family(*canonical, *from)) {
    return std::unexpected{
        UnitError{IncompatibleUnits{.from = *from, .to = *canonical}}};
  }
  const SystemUnits& units = units_of(system);
  return system_unit(units, length_for(units, quantity), *from);
}

std::expected<TimeSeries, UnitError> convert(TimeSeries s, UnitSystem system) {
  auto to = unit_in(system, s.meta().quantity(), s.meta().unit());
  if (not to) {
    return std::unexpected{std::move(to).error()};
  }
  return convert(std::move(s), *to);
}

std::expected<DailySeries, DailyUnitError> convert(DailySeries d,
                                                   UnitSystem system) {
  auto to = unit_in(system, d.meta().quantity(), d.meta().unit());
  if (not to) {
    return std::unexpected{widened(to.error())};
  }
  return convert(std::move(d), *to);
}

}  // namespace mov::core
