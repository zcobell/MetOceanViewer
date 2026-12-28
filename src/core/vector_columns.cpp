// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/vector_columns.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "core_access.hpp"
#include "mov/core/detail/numeric.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "vector_math.hpp"

namespace mov::core {

namespace {

enum class Flow : std::uint8_t { wind, current };

/// What u and v point along: east and north, or the axes of a model's grid.
enum class Axes : std::uint8_t { geographic, grid };

/// Two components by their quantities' tokens.
struct ComponentPair {
  std::string_view u;
  std::string_view v;
  Flow flow;
  Axes axes;
};

// A geographic pair comes before the grid's of the same flow: only the first
// adds a speed.
constexpr std::array<ComponentPair, 4> component_pairs{{
    {.u = token(Quantity::wind_u),
     .v = token(Quantity::wind_v),
     .flow = Flow::wind,
     .axes = Axes::geographic},
    {.u = "x_wind", .v = "y_wind", .flow = Flow::wind, .axes = Axes::grid},
    {.u = token(Quantity::current_u),
     .v = token(Quantity::current_v),
     .flow = Flow::current,
     .axes = Axes::geographic},
    {.u = "sea_water_x_velocity",
     .v = "sea_water_y_velocity",
     .flow = Flow::current,
     .axes = Axes::grid},
}};

SeriesMeta registry_meta(Quantity q, Unit unit) {
  return SeriesMeta::make({.quantity = q,
                           .label = std::string{info(q).long_name},
                           .unit = std::move(unit)});
}

// The registry has no quantity for these; the names are CF's. The tokens are
// in detail::derived_vector_tokens (quantity.hpp).
SeriesMeta generic_meta(const GenericQuantity::Spec& quantity,
                        std::string label, Unit unit) {
  return SeriesMeta::make(
      {.quantity =
           GenericQuantity::parse(quantity).value_or(GenericQuantity::value()),
       .label = std::move(label),
       .unit = std::move(unit)});
}

SeriesMeta speed_meta(Flow flow, SpeedUnit unit) {
  return flow == Flow::wind ? registry_meta(Quantity::wind_speed, unit)
                            : generic_meta({.token = "current_speed",
                                            .standard_name = "sea_water_speed"},
                                           "Current speed", unit);
}

SeriesMeta direction_meta(Flow flow) {
  return flow == Flow::wind
             ? registry_meta(Quantity::wind_direction, degree())
             : generic_meta(
                   {.token = "current_direction",
                    .standard_name = "sea_water_velocity_to_direction"},
                   "Current direction (to)", degree());
}

/// A table's columns of one pair, and how v's values become u's unit.
struct Components {
  ColumnIndex u;
  ColumnIndex v;
  SpeedUnit unit;
  Affine v_to_unit;
};

std::optional<ColumnIndex> column_named(const StationTable& table,
                                        std::string_view wanted) {
  const auto schema = table.schema();
  const auto found = std::ranges::find_if(schema, [wanted](const auto& meta) {
    return token(meta.quantity()) == wanted;
  });
  if (found == schema.end()) {
    return std::nullopt;
  }
  return ColumnIndex{static_cast<std::size_t>(found - schema.begin())};
}

std::optional<SpeedUnit> speed_unit(const StationTable& table, ColumnIndex k) {
  const std::optional<Unit>& unit = table.schema()[k.value()].unit();
  const auto* speed = unit ? std::get_if<SpeedUnit>(&*unit) : nullptr;
  return speed != nullptr ? std::optional{*speed} : std::nullopt;
}

/// nullopt unless both columns are there, in units of speed.
std::optional<Components> components_of(const StationTable& table,
                                        const ComponentPair& pair) {
  const auto u = column_named(table, pair.u);
  const auto v = column_named(table, pair.v);
  if (not u or not v) {
    return std::nullopt;
  }
  const auto u_unit = speed_unit(table, *u);
  const auto v_unit = speed_unit(table, *v);
  if (not u_unit or not v_unit) {
    return std::nullopt;
  }
  return Components{.u = *u,
                    .v = *v,
                    .unit = *u_unit,
                    .v_to_unit = conversion(*v_unit, *u_unit)};
}

Sample converted(Sample s, Affine to_unit) noexcept {
  const std::optional<double> value = s.value();
  return value ? finite_or_missing(to_unit(*value)) : s;
}

// Function objects and not functions: a pointer to a function is not inlined
// into the loop over the samples, which then takes twice as long.

struct SpeedOf {
  Sample operator()(Sample u, Sample v) const noexcept {
    return detail::speed_of(u, v);
  }
};

/// The bearing that `along` times (east, north) points to: 1 for the way it
/// goes, -1 for where it comes from. A zero vector has none.
struct BearingOf {
  double along;

  Sample operator()(Sample east, Sample north) const noexcept {
    if (east.value() == 0.0 and north.value() == 0.0) {
      return Sample{Missing{}};
    }
    return combine(east, north, [this](double x, double y) {
      return detail::compass_degrees(std::atan2(along * x, along * y) /
                                     detail::radians_per_degree);
    });
  }
};

/// `table` with a column of `op(u, v)`, unless it has one of that quantity.
template <class Op>
StationTable with_derived(StationTable table, const Components& of,
                          SeriesMeta meta, Op op) {
  if (table.column_of(meta.quantity())) {
    return table;
  }
  std::vector<Column> per_station = to_vector(
      table.stations() | std::views::transform([&](StationIndex i) {
        Column out(table.times(i).size());
        std::ranges::transform(table.column(i, of.u), table.column(i, of.v),
                               out.begin(), [&](Sample u, Sample v) {
                                 return op(u, converted(v, of.v_to_unit));
                               });
        return out;
      }));
  return std::move(table).with_column(
      detail::CoreAccess::key(),
      Variable{.meta = std::move(meta), .per_station = std::move(per_station)});
}

StationTable with_pair(StationTable table, const ComponentPair& pair) {
  const std::optional<Components> of = components_of(table, pair);
  if (not of) {
    return table;
  }
  table = with_derived(std::move(table), *of, speed_meta(pair.flow, of->unit),
                       SpeedOf{});
  if (pair.axes == Axes::grid) {
    return table;
  }
  return with_derived(std::move(table), *of, direction_meta(pair.flow),
                      BearingOf{.along = pair.flow == Flow::wind ? -1.0 : 1.0});
}

}  // namespace

StationTable with_speed_and_direction(StationTable table) {
  return std::ranges::fold_left(component_pairs, std::move(table), with_pair);
}

}  // namespace mov::core
