// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What `convert` and `fetch` write and how (docs/cli.md): a table of
// instants (io::assemble, mov/io/series_table.hpp) or daily values, to a
// file through the atomic io writers or as text for standard output. The
// functions return values; the caller reports them, so a writer may run on
// a worker thread.

#pragma once

#include <chrono>
#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "mov/cli/network_command.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read.hpp"
#include "mov/io/series_table.hpp"
#include "mov/io/warning.hpp"

namespace mov::cli {

/// What an output holds: instants, or daily values (decision 34).
using SeriesData =
    std::variant<io::InstantSeries, std::vector<io::DailyAtStation>>;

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

}  // namespace mov::cli
