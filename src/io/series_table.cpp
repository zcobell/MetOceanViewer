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
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/part.hpp"

namespace mov::io {

namespace {

/// The sorted union of the columns' times: a left fold of set_union,
/// O(k^2 n) for k columns of n times (k is a station's few columns).
core::TimeAxis union_axis(std::span<const core::TimeSeries> columns) {
  return std::ranges::fold_left(
      columns, core::TimeAxis{},
      [](const core::TimeAxis& axis, const core::TimeSeries& s) {
        core::TimeAxis merged;
        merged.reserve(axis.size() + s.times().size());
        std::ranges::set_union(axis, s.times(), std::back_inserter(merged));
        return merged;
      });
}

/// The series' samples into `out`, a column on `axis` (a superset of its
/// times) that is Missing until filled: one merge pass.
void fill_on_axis(core::Column& out, const core::TimeSeries& s,
                  std::span<const core::Time> axis) {
  const auto times = s.times();
  const auto samples = s.samples();
  std::size_t j = 0;
  for (std::size_t i = 0; i < axis.size() and j < times.size(); ++i) {
    if (axis[i] == times[j]) {
      out[i] = samples[j];
      ++j;
    }
  }
}

/// The variable of each quantity token, in the order first met, with the
/// metadata of its first series and the station that had it.
struct Schema {
  std::vector<core::Variable> variables;
  std::vector<core::StationKey> first_station;

  /// The index of the variable of `s`'s token, added if `s` is the first
  /// series with it.
  [[nodiscard]] std::size_t index_of(const core::TimeSeries& s,
                                     const core::StationKey& station) {
    const std::string_view token = core::token(s.meta().quantity());
    const auto it = std::ranges::find(
        variables, token,
        [](const core::Variable& v) { return core::token(v.meta.quantity()); });
    if (it != variables.end()) {
      return static_cast<std::size_t>(it - variables.begin());
    }
    variables.push_back(core::Variable{.meta = s.meta(), .per_station = {}});
    first_station.push_back(station);
    return variables.size() - 1;
  }
};

/// A station's series of variable `k`'s token as the variable holds it
/// (the first station's passes unchanged), checked in assemble's order
/// after DuplicateQuantity: the quantity, the datum, then the unit
/// (io::to_unit_of: the first station's unit wins; no unit converts only
/// to no unit).
std::expected<core::TimeSeries, AssembleError> fitted(
    const Schema& schema, std::size_t k, core::TimeSeries s,
    const core::StationKey& station) {
  const core::SeriesMeta& meta = schema.variables[k].meta;
  if (s.meta().quantity() != meta.quantity()) {
    return std::unexpected{
        QuantityConflict{.station = station,
                         .token = std::string{core::token(meta.quantity())},
                         .first_station = schema.first_station[k]}};
  }
  if (s.meta().datum() != meta.datum()) {
    return std::unexpected{
        DatumConflict{.station = station,
                      .quantity = meta.quantity(),
                      .found = s.meta().datum(),
                      .first_station = schema.first_station[k],
                      .expected = meta.datum()}};
  }
  return to_unit_of(meta, std::move(s))
      .transform_error([&](const UnitMismatch& m) {
        return AssembleError{
            UnitConflict{.station = station,
                         .quantity = meta.quantity(),
                         .found = m.other,
                         .first_station = schema.first_station[k],
                         .expected = m.first}};
      });
}

}  // namespace

std::expected<InstantSeries, AssembleError> assemble(
    std::vector<StationColumns> stations) {
  // Pass 1: the schema, and the variable of each station's each column.
  Schema schema;
  std::vector<std::vector<std::size_t>> variable_of;
  variable_of.reserve(stations.size());
  for (const StationColumns& s : stations) {
    std::vector<std::size_t>& variable = variable_of.emplace_back();
    variable.reserve(s.columns.size());
    for (const core::TimeSeries& c : s.columns) {
      variable.push_back(schema.index_of(c, s.station.id));
    }
  }
  std::vector<core::TimeAxis> axes;
  std::vector<core::StationRow> rows;
  std::vector<ColumnSublocation> sublocations;
  for (StationColumns& s : stations) {
    const std::size_t i = rows.size();
    const std::vector<std::size_t>& variable = variable_of[i];
    core::TimeAxis axis = union_axis(s.columns);
    std::vector<bool> taken(schema.variables.size(), false);
    for (core::Variable& v : schema.variables) {
      v.per_station.emplace_back(axis.size());  // all Missing until filled
    }
    for (const std::size_t j :
         std::views::iota(std::size_t{0}, s.columns.size())) {
      core::TimeSeries& c = s.columns[j];
      const std::size_t k = variable[j];
      if (taken[k]) {
        return std::unexpected{DuplicateQuantity{
            .station = s.station.id, .quantity = c.meta().quantity()}};
      }
      auto series = fitted(schema, k, std::move(c), s.station.id);
      if (not series) {
        return std::unexpected{std::move(series).error()};
      }
      taken[k] = true;
      fill_on_axis(schema.variables[k].per_station[i], *series, axis);
      if (s.sublocation) {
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
  auto table = core::StationTable::make(std::move(schema.variables),
                                        std::move(axes), std::move(rows));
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
