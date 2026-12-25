// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The daily station netCDF file (docs/station-netcdf.md 16, decision 34)
// rides on the table writer and the v5 reader: daily values become a one-
// column StationTable whose times are the days' 00:00, written with what a
// daily file adds (DailyColumn), and a daily file is read as such a table and
// turned back into days. station_netcdf_write.cpp writes the table;
// station_netcdf_daily.cpp converts both ways and holds the daily writer's
// entry points; station_netcdf_dispatch.cpp the reader's. Private to src/io/.

#pragma once

#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

#include "mov/core/provider/usgs.hpp"
#include "mov/core/station_table.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/detail/atomic_file.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_written.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/io/warning.hpp"

namespace mov::io::detail::station_nc {

/// What a daily file writes besides its table: the statistic of its one
/// column and its CF method (resolved by daily_cell_method, so the writer
/// cannot meet a statistic without one), and each station's sublocation (in
/// table order).
struct DailyColumn {
  core::usgs::StatisticId statistic;
  CellMethod method;
  std::vector<std::optional<core::usgs::Sublocation>> sublocations;
};

/// The table writer (validate_station_netcdf, write_station_netcdf) with a
/// daily file's additions when `daily` is engaged.
[[nodiscard]] std::expected<std::vector<Warning>, Error> validate_table(
    const core::StationTable& table, const StationNcWriteOptions& options,
    const StationNcWriteLimits& limits,
    const std::optional<DailyColumn>& daily);
/// How a write runs: the atomic write's test hooks and the stop token
/// (checked between the data variables and before the rename).
struct WriteControl {
  FaultInjector fault{};
  core::StopToken stop{};
};
[[nodiscard]] std::expected<FileWritten, Error> write_table(
    const std::filesystem::path& path, const core::StationTable& table,
    const StationNcWriteOptions& options, std::chrono::sys_seconds now,
    const std::optional<DailyColumn>& daily, const WriteControl& control);

/// The daily values of the table a daily file was read into: its stations
/// in order, each with its days (a time that is not 00:00 is
/// `time_not_midnight`, with `file_station[i]` and the index), the one
/// column's samples, `statistic` and `sublocations[i]`.
[[nodiscard]] std::expected<std::vector<DailyAtStation>, Error> daily_stations(
    const core::StationTable& table, core::usgs::StatisticId statistic,
    std::span<const std::optional<core::usgs::Sublocation>> sublocations,
    std::span<const std::size_t> file_station);

}  // namespace mov::io::detail::station_nc
