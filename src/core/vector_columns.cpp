// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/vector_columns.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "core_access.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "series_rebuild.hpp"
#include "vector_math.hpp"

namespace mov::core {

namespace {

enum class Flow : std::uint8_t { wind, current };

/// Two components by their quantities' tokens.
struct ComponentPair {
  std::string_view u;
  std::string_view v;
  Flow flow;
  /// Whether its direction from north is derived too.
  bool has_direction;
};

// A geographic pair comes before the grid's of the same flow: only the first
// gives a speed.
constexpr std::array<ComponentPair, 4> component_pairs{{
    {.u = token(Quantity::wind_u),
     .v = token(Quantity::wind_v),
     .flow = Flow::wind,
     .has_direction = true},
    {.u = "x_wind", .v = "y_wind", .flow = Flow::wind, .has_direction = false},
    {.u = token(Quantity::current_u),
     .v = token(Quantity::current_v),
     .flow = Flow::current,
     .has_direction = false},
    {.u = "sea_water_x_velocity",
     .v = "sea_water_y_velocity",
     .flow = Flow::current,
     .has_direction = false},
}};

/// The CF standard name of a component. The grid's have it as their token.
constexpr std::string_view standard_name(std::string_view component) noexcept {
  const std::optional<Quantity> q = parse_quantity_token(component);
  return q ? info(*q).standard_name : component;
}

SeriesMeta registry_meta(Quantity q, Unit unit) {
  return SeriesMeta::make({.quantity = q,
                           .label = std::string{info(q).long_name},
                           .unit = std::move(unit)});
}

SeriesMeta speed_meta(Flow flow, SpeedUnit unit) {
  if (flow == Flow::wind) {
    return registry_meta(Quantity::wind_speed, unit);
  }
  // The registry has no such quantity; the name is CF's.
  return SeriesMeta::make(
      {.quantity = GenericQuantity::parse({.token = detail::current_speed_token,
                                           .standard_name = "sea_water_speed"})
                       .value(),
       .label = "Current speed",
       .unit = unit});
}

/// A table's columns of one pair, and how v's values become u's unit.
struct Components {
  ColumnIndex u;
  ColumnIndex v;
  SpeedUnit unit;
  Affine v_to_u_unit;
};

using Schema = std::span<const SeriesMeta>;

/// The column of `schema` whose quantity has `token`, if any.
std::optional<ColumnIndex> column_of(Schema schema, std::string_view token) {
  const auto found = std::ranges::find(schema, token, [](const SeriesMeta& m) {
    return core::token(m.quantity());
  });
  return found != schema.end()
             ? std::optional{ColumnIndex{static_cast<std::size_t>(
                   std::ranges::distance(schema.begin(), found))}}
             : std::nullopt;
}

std::optional<SpeedUnit> speed_unit(Schema schema, ColumnIndex k) {
  const std::optional<Unit>& unit = schema[k.value()].unit();
  const auto* speed = unit ? std::get_if<SpeedUnit>(&*unit) : nullptr;
  return speed != nullptr ? std::optional{*speed} : std::nullopt;
}

/// Whether the table has a second column of what `component` is: the readers
/// give a quantity to the first of them, and the others stay generic.
bool is_ambiguous(Schema schema, std::string_view component) {
  return std::ranges::any_of(schema, [component](const auto& meta) {
    const auto* const other = std::get_if<GenericQuantity>(&meta.quantity());
    return other != nullptr and other->token() != component and
           other->standard_name() == standard_name(component);
  });
}

/// nullopt unless both columns are there, in units of speed, and belong
/// together.
std::optional<Components> components_of(Schema schema,
                                        const ComponentPair& pair) {
  const auto u = column_of(schema, pair.u);
  const auto v = column_of(schema, pair.v);
  if (not u or not v or is_ambiguous(schema, pair.u) or
      is_ambiguous(schema, pair.v)) {
    return std::nullopt;
  }
  const auto u_unit = speed_unit(schema, *u);
  const auto v_unit = speed_unit(schema, *v);
  if (not u_unit or not v_unit) {
    return std::nullopt;
  }
  return Components{.u = *u,
                    .v = *v,
                    .unit = *u_unit,
                    .v_to_u_unit = conversion(*v_unit, *u_unit)};
}

/// Where the wind (u, v) blows from.
constexpr auto wind_from = [](Sample u, Sample v) noexcept {
  return detail::direction_of(u, v, [](double east, double north) {
    return detail::compass_bearing(-east, -north);
  });
};

}  // namespace

std::vector<DerivedColumn> derived_columns(Schema schema) {
  std::vector<DerivedColumn> derived;
  const auto add = [&](DerivedColumn column) {
    const std::string_view added = token(column.meta().quantity());
    const bool known =
        column_of(schema, added) or
        std::ranges::contains(derived, added, [](const DerivedColumn& d) {
          return token(d.meta().quantity());
        });
    if (not known) {
      derived.push_back(std::move(column));
    }
  };
  for (const ComponentPair& pair : component_pairs) {
    const std::optional<Components> of = components_of(schema, pair);
    if (not of) {
      continue;
    }
    add({speed_meta(pair.flow, of->unit), DerivedColumn::Kind::speed, of->u,
         of->v, of->v_to_u_unit});
    if (pair.has_direction) {
      add({registry_meta(Quantity::wind_direction, degree()),
           DerivedColumn::Kind::direction_from, of->u, of->v, of->v_to_u_unit});
    }
  }
  return derived;
}

TimeSeries derive(const StationTable& table, StationIndex station,
                  const DerivedColumn& column) {
  assert(station.value() < table.size());
  const auto computed = [&](auto op) {
    return detail::zip_samples(
        table.column(station, column.u_), table.column(station, column.v_),
        [&](Sample u, Sample v) {
          return op(u, detail::apply_affine(column.v_to_u_unit_, v));
        });
  };
  const bool speed = column.kind_ == DerivedColumn::Kind::speed;
  const std::span<const Time> times = table.times(station);
  return TimeSeries{
      detail::CoreAccess::key(), TimeAxis(times.begin(), times.end()),
      speed ? computed(detail::speed_of) : computed(wind_from), column.meta()};
}

bool has_value(const StationTable& table, StationIndex station,
               const DerivedColumn& column) {
  assert(station.value() < table.size());
  return has_value(table, station, column,
                   {.first = 0, .count = table.times(station).size()});
}

bool has_value(const StationTable& table, StationIndex station,
               const DerivedColumn& column, const SampleSpan& samples) {
  assert(station.value() < table.size());
  const auto of_span = [&](ColumnIndex component) {
    return table.column(station, component)
        .subspan(samples.first, samples.count);
  };
  const std::span<const Sample> u = of_span(column.u_);
  const std::span<const Sample> v = of_span(column.v_);
  // Computed as derive computes it: a calm has a speed and no direction.
  const auto some = [&](auto op) {
    return std::ranges::mismatch(u, v, [&](Sample a, Sample b) {
             return not op(a, detail::apply_affine(column.v_to_u_unit_, b))
                            .is_value();
           }).in1 != u.end();
  };
  return column.kind_ == DerivedColumn::Kind::speed ? some(detail::speed_of)
                                                    : some(wind_from);
}

}  // namespace mov::core
