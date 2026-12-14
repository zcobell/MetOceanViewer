// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What `convert` and `fetch` write and how (docs/cli.md): a table of
// instants or daily values, to a file through the atomic io writers or as
// text for standard output. The functions return values; the caller reports
// them, so a writer may run on a worker thread.

#pragma once

#include <chrono>
#include <cstddef>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "mov/cli/network_command.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read.hpp"
#include "mov/io/warning.hpp"

namespace mov::cli {

/// A table of instants and the sensor of its columns that are not their
/// site's main one (USGS sublocations, written by the JSON writer).
struct InstantSeries {
  core::StationTable table;
  std::vector<io::ColumnSublocation> sublocations{};
};

/// What an output holds: instants, or daily values (decision 34).
using SeriesData = std::variant<InstantSeries, std::vector<io::DailyAtStation>>;

/// A writer's warnings, or why it did not write.
using Written = std::expected<std::vector<io::Warning>, io::Error>;

/// The data streamed into its file by the io writer: on any error but
/// io::target_replaced() the target is untouched. `stop` is checked between the
/// writer's chunks and before the rename (a stop is io::Cancelled). `now` is
/// what a station netCDF file records as its creation. IMEDS of daily values is
/// FormatError unsupported_cadence.
[[nodiscard]] Written write_series(const FileOutput& output,
                                   const SeriesData& data,
                                   std::chrono::sys_seconds now,
                                   const core::StopToken& stop);

/// The data as text in `format`, whole (standard output is written only
/// when the run succeeds). `stop` is checked before and after the text is
/// built (io's formatters build it in one pass); a stop is io::Cancelled.
[[nodiscard]] std::expected<io::Read<std::string>, io::Error> format_series(
    const SeriesData& data, TextFormat format, const core::StopToken& stop);

[[nodiscard]] std::size_t samples_in(const SeriesData& data);

/// The daily values of all the stations.
[[nodiscard]] std::size_t daily_samples(
    std::span<const io::DailyAtStation> stations);

/// One station's columns as a fetch delivered them, for assemble().
struct StationColumns {
  core::FileStation station;
  std::vector<core::TimeSeries> columns;
  /// The sensor every column measures when it is not the site's main one.
  std::optional<core::usgs::Sublocation> sublocation{};
};

/// A quantity whose series at a later station has a unit that does not
/// convert to the unit it has at the first station that has it.
struct UnitConflict {
  core::StationKey station;
  core::QuantityId quantity;
  friend bool operator==(const UnitConflict&, const UnitConflict&) = default;
};

using AssembleError = std::variant<core::TableError, UnitConflict>;

/// The stations as one table: the schema is every quantity in the order
/// first met (station by station, column by column), each with the
/// metadata of its first series; a later series of a quantity is converted
/// to that unit (core::convert) when its unit differs. Each station's axis
/// is the union of its columns' times, and a column is Missing where it has
/// no sample; a station without a quantity has it all Missing.
/// Precondition: no station has a quantity twice (columns_of picks one
/// column per quantity; the --column list has no repeats).
[[nodiscard]] std::expected<InstantSeries, AssembleError> assemble(
    std::vector<StationColumns> stations);

/// A series `--units` could not convert: its station, its quantity, and
/// why (StatisticNotConvertible only for daily values).
struct UnitRefused {
  core::StationKey station;
  core::QuantityId quantity;
  core::DailyUnitError reason;
  friend bool operator==(const UnitRefused&, const UnitRefused&) = default;
};

/// Every series in the unit `system` gives it (core::convert), before
/// assemble; a series in that unit already is kept as it is. The error is
/// every series that cannot be converted, in station and column order.
[[nodiscard]] std::expected<std::vector<StationColumns>,
                            std::vector<UnitRefused>>
in_system(std::vector<StationColumns> stations, core::UnitSystem system);
[[nodiscard]] std::expected<std::vector<io::DailyAtStation>,
                            std::vector<UnitRefused>>
in_system(std::vector<io::DailyAtStation> stations, core::UnitSystem system);

}  // namespace mov::cli
