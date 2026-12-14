// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/series_output.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <expected>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/cli/network_command.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/total_size.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/csv_export.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/error.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/part.hpp"
#include "mov/io/read.hpp"
#include "mov/io/series_json.hpp"
#include "mov/io/station_netcdf.hpp"

namespace mov::cli {

namespace {

using Daily = std::vector<io::DailyAtStation>;

Written no_warnings(std::expected<void, io::Error>&& r) {
  return std::move(r).transform([] { return std::vector<io::Warning>{}; });
}

/// IMEDS has no daily form (decision 34): its rows are instants.
io::Error no_daily_imeds() {
  return io::FormatError{.code = io::FormatErrc::unsupported_cadence,
                         .subject = "IMEDS"};
}

std::expected<io::Read<std::string>, io::Error> as_text(
    std::expected<std::string, io::FormatError>&& r) {
  return std::move(r)
      .transform([](std::string text) { return io::pure(std::move(text)); })
      .transform_error(io::lift<io::Error>);
}

std::expected<io::Read<std::string>, io::Error> format_text(
    const InstantSeries& data, TextFormat format) {
  switch (format) {
    case TextFormat::imeds:
      return io::format_imeds(data.table).transform_error(io::lift<io::Error>);
    case TextFormat::csv:
      return io::pure(io::format_csv(data.table));
    case TextFormat::json:
      return as_text(io::format_series_json(data.table, data.sublocations));
  }
  std::unreachable();  // the switch is total
}

std::expected<io::Read<std::string>, io::Error> format_text(
    std::span<const io::DailyAtStation> stations, TextFormat format) {
  switch (format) {
    case TextFormat::imeds:
      return std::unexpected{no_daily_imeds()};
    case TextFormat::csv:
      return io::pure(io::format_csv(stations));
    case TextFormat::json:
      return as_text(io::format_series_json(stations));
  }
  std::unreachable();  // the switch is total
}

Written write_file(const FileOutput& output, const InstantSeries& data,
                   std::chrono::sys_seconds now, const core::StopToken& stop) {
  switch (output.format) {
    case OutputFormat::netcdf:
      return io::write_station_netcdf(output.path, data.table, {}, now, stop);
    case OutputFormat::imeds:
      return io::write_imeds(output.path, data.table, "MetOceanViewer", stop);
    case OutputFormat::csv:
      return no_warnings(io::write_csv(output.path, data.table, stop));
    case OutputFormat::json:
      return no_warnings(io::write_series_json(output.path, data.table,
                                               data.sublocations, stop));
  }
  std::unreachable();  // the switch is total
}

Written write_file(const FileOutput& output,
                   std::span<const io::DailyAtStation> stations,
                   std::chrono::sys_seconds now, const core::StopToken& stop) {
  switch (output.format) {
    case OutputFormat::netcdf:
      return io::write_station_netcdf(output.path, stations, {}, now, stop);
    case OutputFormat::imeds:
      return std::unexpected{no_daily_imeds()};
    case OutputFormat::csv:
      return no_warnings(io::write_csv(output.path, stations, stop));
    case OutputFormat::json:
      return no_warnings(io::write_series_json(output.path, stations, stop));
  }
  std::unreachable();  // the switch is total
}

// ---- assemble ---------------------------------------------------------------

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
  return io::to_unit_of(variable.meta, std::move(s))
      .transform_error([&](const io::UnitMismatch&) {
        return UnitConflict{.station = station,
                            .quantity = variable.meta.quantity()};
      });
}

}  // namespace

Written write_series(const FileOutput& output, const SeriesData& data,
                     std::chrono::sys_seconds now,
                     const core::StopToken& stop) {
  return std::visit(
      [&](const auto& d) { return write_file(output, d, now, stop); }, data);
}

std::expected<io::Read<std::string>, io::Error> format_series(
    const SeriesData& data, TextFormat format, const core::StopToken& stop) {
  if (stop.stop_requested()) {
    return std::unexpected{io::Error{io::Cancelled{}}};
  }
  auto text =
      std::visit([&](const auto& d) { return format_text(d, format); }, data);
  if (stop.stop_requested()) {
    return std::unexpected{io::Error{io::Cancelled{}}};
  }
  return text;
}

std::size_t daily_samples(std::span<const io::DailyAtStation> stations) {
  return core::total_size(stations |
                          std::views::transform(&io::DailyAtStation::data));
}

std::size_t samples_in(const SeriesData& data) {
  return std::visit(
      core::Overloaded{
          [](const InstantSeries& t) { return t.table.total_samples(); },
          [](const Daily& d) { return daily_samples(d); }},
      data);
}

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
  std::vector<io::ColumnSublocation> sublocations;
  for (StationColumns& s : stations) {
    const std::size_t i = rows.size();
    core::TimeAxis axis = union_axis(s.columns);
    [[maybe_unused]] std::vector<bool> filled(schema.variables.size(), false);
    for (core::Variable& v : schema.variables) {
      v.per_station.emplace_back(axis.size());  // all Missing until filled
    }
    for (core::TimeSeries& c : s.columns) {
      const std::size_t k = schema.index_of(c);
      assert(not filled[k] and "assemble: a station has a quantity twice");
      filled[k] = true;
      auto series = in_unit_of(schema.variables[k], std::move(c), s.station.id);
      if (not series) {
        return std::unexpected{AssembleError{series.error()}};
      }
      schema.variables[k].per_station[i] = on_axis(*series, axis);
      if (s.sublocation) {
        sublocations.push_back(
            io::ColumnSublocation{.station = core::StationIndex{i},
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
      // Moved in: on a refusal the run fails and the series is not needed.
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

std::expected<std::vector<io::DailyAtStation>, std::vector<UnitRefused>>
in_system(std::vector<io::DailyAtStation> stations, core::UnitSystem system) {
  std::vector<UnitRefused> refused;
  for (io::DailyAtStation& s : stations) {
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

}  // namespace mov::cli
