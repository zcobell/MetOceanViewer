// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/series_table.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/part.hpp"

namespace mov::io {

namespace {

/// The times of any column.
core::TimeAxis union_axis(std::span<const core::TimeSeries> columns) {
  return core::merged_times(core::to_vector(
      columns | std::views::transform(
                    [](const core::TimeSeries& s) { return s.times(); })));
}

/// The series' samples into `out`, a column on `axis` (a superset of its
/// times) that is Missing until filled: one merge pass.
void fill_on_axis(core::Column& out, const core::TimeSeries& s,
                  std::span<const core::Time> axis) {
  core::for_each_common_time(
      axis, s.times(),
      [&](std::size_t i, std::size_t j) { out[i] = s.samples()[j]; });
}

std::string_view token_of(const TableColumn& c) {
  return core::token(c.meta->quantity());
}

/// The first of `earlier` with `later`'s token; nullptr without one.
const TableColumn* first_alike(std::span<const TableColumn> earlier,
                               const TableColumn& later) {
  const auto it = std::ranges::find(earlier, token_of(later), token_of);
  return it == earlier.end() ? nullptr : &*it;
}

/// Whether the label says more than the token. The netCDF writer names an
/// unlabelled variable by its token, which then reads back as its label.
bool tells_more(const core::SeriesMeta& m) {
  return not m.label().empty() and m.label() != core::token(m.quantity());
}

/// Whether two series of one token measure one quantity (QuantityConflict).
bool same_quantity(const core::SeriesMeta& a, const core::SeriesMeta& b) {
  const bool generic =
      std::holds_alternative<core::GenericQuantity>(a.quantity());
  return a.quantity() == b.quantity() and
         (not generic or not tells_more(a) or not tells_more(b) or
          a.label() == b.label());
}

/// The first rule that `later` breaks, in assemble's order: against the
/// earlier columns `at_station` of its station and the table's.
std::optional<AssembleError> refusal(std::span<const TableColumn> at_station,
                                     const TableRepresentatives& earlier,
                                     const TableColumn& later) {
  using Refusal = std::optional<AssembleError>;
  return Refusal{duplicate_quantity(at_station, later)}
      .or_else([&] { return Refusal{quantity_conflict(earlier, later)}; })
      .or_else([&] { return Refusal{datum_conflict(earlier, later)}; })
      .or_else([&] { return Refusal{unit_conflict(earlier, later)}; });
}

/// The columns of all the stations, checked in order.
std::expected<std::vector<TableColumn>, AssembleError> checked_columns(
    std::span<const StationColumns> stations) {
  std::vector<TableColumn> columns;
  TableRepresentatives representatives;
  for (const StationColumns& s : stations) {
    const std::size_t station_begin = columns.size();
    for (const core::TimeSeries& c : s.columns) {
      const TableColumn column{.station = &s.station.id, .meta = &c.meta()};
      if (auto refused = refusal(std::span{columns}.subspan(station_begin),
                                 representatives, column)) {
        return std::unexpected{*std::move(refused)};
      }
      columns.push_back(column);
      representatives.add(column);
    }
  }
  return columns;
}

}  // namespace

std::optional<DuplicateQuantity> duplicate_quantity(
    std::span<const TableColumn> earlier, const TableColumn& later) {
  if (first_alike(earlier, later) == nullptr) {
    return std::nullopt;
  }
  return DuplicateQuantity{.station = *later.station,
                           .quantity = later.meta->quantity()};
}

TableRepresentatives::TableRepresentatives(
    std::span<const TableColumn> columns) {
  std::ranges::for_each(columns, [this](const TableColumn& c) { add(c); });
}

void TableRepresentatives::add(const TableColumn& accepted) {
  const auto stands_for = [&accepted](const TableColumn& c) {
    return token_of(c) == token_of(accepted) and
           (tells_more(*c.meta) or not tells_more(*accepted.meta));
  };
  if (std::ranges::none_of(columns_, stands_for)) {
    columns_.push_back(accepted);
  }
}

std::optional<QuantityConflict> quantity_conflict(
    const TableRepresentatives& earlier, const TableColumn& later) {
  // Not only the first of the token: that one may have no label.
  const auto other =
      std::ranges::find_if(earlier.columns(), [&later](const TableColumn& c) {
        return token_of(c) == token_of(later) and
               not same_quantity(*c.meta, *later.meta);
      });
  if (other == earlier.columns().end()) {
    return std::nullopt;
  }
  return QuantityConflict{.station = *later.station,
                          .token = std::string{token_of(later)},
                          .first_station = *other->station};
}

std::optional<DatumConflict> datum_conflict(const TableRepresentatives& earlier,
                                            const TableColumn& later) {
  const TableColumn* first = first_alike(earlier.columns(), later);
  if (first == nullptr or first->meta->datum() == later.meta->datum()) {
    return std::nullopt;
  }
  return DatumConflict{.station = *later.station,
                       .quantity = later.meta->quantity(),
                       .found = later.meta->datum(),
                       .first_station = *first->station,
                       .expected = first->meta->datum()};
}

std::optional<UnitConflict> unit_conflict(const TableRepresentatives& earlier,
                                          const TableColumn& later) {
  const TableColumn* first = first_alike(earlier.columns(), later);
  if (first == nullptr) {
    return std::nullopt;
  }
  // As to_unit_of converts: no unit converts to no unit alone.
  const std::optional<core::Unit>& to = first->meta->unit();
  const std::optional<core::Unit>& from = later.meta->unit();
  if (from == to or (from and to and core::conversion(*from, *to))) {
    return std::nullopt;
  }
  return UnitConflict{.station = *later.station,
                      .quantity = later.meta->quantity(),
                      .found = from,
                      .first_station = *first->station,
                      .expected = to};
}

std::vector<core::SeriesMeta> table_schema(
    std::span<const TableColumn> columns) {
  std::vector<core::SeriesMeta> schema;
  for (const TableColumn& c : columns) {
    const auto it = std::ranges::find(
        schema, token_of(c),
        [](const core::SeriesMeta& m) { return core::token(m.quantity()); });
    if (it == schema.end()) {
      schema.push_back(*c.meta);
    } else if (it->label() != c.meta->label()) {
      // An empty label stays empty: the next one is equal to it or differs.
      *it = std::move(*it).with_label({});
    }
  }
  return schema;
}

std::expected<InstantSeries, AssembleError> assemble(
    std::vector<StationColumns> stations) {
  std::vector<core::Variable> variables;
  {
    // The columns look into `stations`, which gives its series away below.
    const auto columns = checked_columns(stations);
    if (not columns) {
      return std::unexpected{columns.error()};
    }
    variables = core::to_vector(
        table_schema(*columns) |
        std::views::transform([](const core::SeriesMeta& meta) {
          return core::Variable{.meta = meta, .per_station = {}};
        }));
  }
  std::vector<core::TimeAxis> axes;
  std::vector<core::StationRow> rows;
  std::vector<ColumnSublocation> sublocations;
  for (StationColumns& s : stations) {
    const std::size_t i = rows.size();
    core::TimeAxis axis = union_axis(s.columns);
    for (core::Variable& v : variables) {
      v.per_station.emplace_back(axis.size());  // all Missing until filled
    }
    for (core::TimeSeries& c : s.columns) {
      const auto variable =
          std::ranges::find(variables, core::token(c.meta().quantity()),
                            [](const core::Variable& v) {
                              return core::token(v.meta.quantity());
                            });
      // unit_conflict has passed it.
      const core::TimeSeries series =
          to_unit_of(variable->meta, std::move(c)).value();
      fill_on_axis(variable->per_station[i], series, axis);
      if (s.sublocation) {
        const auto k = static_cast<std::size_t>(variable - variables.begin());
        sublocations.push_back(
            ColumnSublocation{.station = core::StationIndex{i},
                              .column = core::ColumnIndex{k},
                              .sublocation = *s.sublocation});
      }
    }
    axes.push_back(std::move(axis));
    rows.push_back(
        core::StationRow{.station = std::move(s.station), .axis = i});
  }
  auto table = core::StationTable::make(std::move(variables), std::move(axes),
                                        std::move(rows));
  if (not table) {
    return std::unexpected{AssembleError{table.error()}};
  }
  return InstantSeries{.table = *std::move(table),
                       .sublocations = std::move(sublocations)};
}

std::expected<std::vector<StationColumns>, std::vector<UnitRefused>> in_system(
    std::vector<StationColumns> stations, core::UnitSystem system) {
  std::vector<UnitRefused> refused;
  for (StationColumns& s : stations) {
    for (core::TimeSeries& column : s.columns) {
      // Moved in: on a refusal the caller fails and the series is not
      // needed.
      core::QuantityId quantity = column.meta().quantity();
      auto converted = core::convert(std::move(column), system);
      if (converted) {
        column = *std::move(converted);
      } else {
        refused.push_back(
            UnitRefused{.station = s.station.id,
                        .quantity = std::move(quantity),
                        .reason = core::widened(converted.error())});
      }
    }
  }
  if (not refused.empty()) {
    return std::unexpected{std::move(refused)};
  }
  return stations;
}

std::expected<std::vector<DailyAtStation>, std::vector<UnitRefused>> in_system(
    std::vector<DailyAtStation> stations, core::UnitSystem system) {
  std::vector<UnitRefused> refused;
  for (DailyAtStation& s : stations) {
    core::QuantityId quantity = s.data.meta().quantity();
    auto converted = core::convert(std::move(s.data), system);
    if (converted) {
      s.data = *std::move(converted);
    } else {
      refused.push_back(UnitRefused{.station = s.station.id,
                                    .quantity = std::move(quantity),
                                    .reason = converted.error()});
    }
  }
  if (not refused.empty()) {
    return std::unexpected{std::move(refused)};
  }
  return stations;
}

}  // namespace mov::io
