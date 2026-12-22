// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/series_table.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <iterator>
#include <span>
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

/// The series' samples on `axis` (a superset of its times), Missing
/// elsewhere: one merge pass.
core::Column on_axis(const core::TimeSeries& s,
                     std::span<const core::Time> axis) {
  core::Column out(axis.size());
  const auto times = s.times();
  const auto samples = s.samples();
  std::size_t j = 0;
  for (std::size_t i = 0; i < axis.size() and j < times.size(); ++i) {
    if (axis[i] == times[j]) {
      out[i] = samples[j];
      ++j;
    }
  }
  return out;
}

/// The variable of each quantity, in the order first met, with the
/// metadata of its first series.
struct Schema {
  std::vector<core::Variable> variables;

  [[nodiscard]] std::size_t index_of(const core::TimeSeries& s) {
    const auto it = std::ranges::find(
        variables, s.meta().quantity(),
        [](const core::Variable& v) { return v.meta.quantity(); });
    if (it != variables.end()) {
      return static_cast<std::size_t>(it - variables.begin());
    }
    variables.push_back(core::Variable{.meta = s.meta(), .per_station = {}});
    return variables.size() - 1;
  }
};

/// The series in the unit of the variable's metadata (the first station's:
/// io's fold rule), unless that variable has no unit.
std::expected<core::TimeSeries, UnitConflict> in_unit_of(
    const core::Variable& variable, core::TimeSeries s,
    const core::StationKey& station) {
  if (not variable.meta.unit()) {
    return s;
  }
  return to_unit_of(variable.meta, std::move(s))
      .transform_error([&](const UnitMismatch&) {
        return UnitConflict{.station = station,
                            .quantity = variable.meta.quantity()};
      });
}

/// A station's series of `variable`'s quantity as the variable holds it,
/// in assemble's check order. `taken`: the station has a column of that
/// quantity already.
std::expected<core::TimeSeries, AssembleError> fitted(
    const core::Variable& variable, bool taken, core::TimeSeries s,
    const core::StationKey& station) {
  if (taken) {
    return std::unexpected{DuplicateQuantity{
        .station = station, .quantity = variable.meta.quantity()}};
  }
  if (s.meta().datum() != variable.meta.datum()) {
    return std::unexpected{DatumConflict{.station = station,
                                         .quantity = variable.meta.quantity()}};
  }
  return in_unit_of(variable, std::move(s), station)
      .transform_error([](UnitConflict c) { return AssembleError{c}; });
}

}  // namespace

std::expected<InstantSeries, AssembleError> assemble(
    std::vector<StationColumns> stations) {
  Schema schema;
  for (const StationColumns& s : stations) {
    for (const core::TimeSeries& c : s.columns) {
      static_cast<void>(schema.index_of(c));
    }
  }
  std::vector<core::TimeAxis> axes;
  std::vector<core::StationRow> rows;
  std::vector<ColumnSublocation> sublocations;
  for (StationColumns& s : stations) {
    const std::size_t i = rows.size();
    core::TimeAxis axis = union_axis(s.columns);
    std::vector<bool> taken(schema.variables.size(), false);
    for (core::Variable& v : schema.variables) {
      v.per_station.emplace_back(axis.size());  // all Missing until filled
    }
    for (core::TimeSeries& c : s.columns) {
      const std::size_t k = schema.index_of(c);
      auto series =
          fitted(schema.variables[k], taken[k], std::move(c), s.station.id);
      if (not series) {
        return std::unexpected{std::move(series).error()};
      }
      taken[k] = true;
      schema.variables[k].per_station[i] = on_axis(*series, axis);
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
