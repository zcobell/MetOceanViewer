// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <compare>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"

namespace mov::io {

/// A station table as CSV in long format: RFC 4180, UTF-8 without a byte
/// order mark, rows ended by CRLF, one row per sample, ordered by station,
/// then schema column, then time.
///
///   station_id,station_name,time_utc,quantity,value,status,unit,datum
///   8413320,Bar Harbor,2015-07-01T00:00:00.000Z,value,2.605000,value,m,MLLW
///   8413320,Bar Harbor,2015-07-01T00:06:00.000Z,value,,missing,m,MLLW
///
/// - `time_utc` is ISO 8601 in UTC with milliseconds and a `Z`. A year
///   outside 0000-9999 is printed with as many digits as it needs (a minus
///   sign for a negative one).
/// - `value` is `{:.6f}`; it is empty unless `status` is `value`, so the
///   column stays numeric for pandas and spreadsheets. `status` is `value`,
///   `missing` or `dry`.
/// - `quantity` is the registry token (or the generic token), `unit` the
///   display symbol and `datum` the datum token; the last two are empty when
///   unset.
/// - A text cell (id, name, quantity, unit, datum) that starts with one of
///   `= + - @`, a tab or a CR gets a leading `'`, so a spreadsheet does not
///   run it as a formula. The cells the writer formats itself (time and
///   value) are exempt: `-1.5` stays a number. A cell with a comma, a double
///   quote, CR or LF is quoted, and a quote inside doubled.
///
/// A table with no stations or no columns is the header line alone.
[[nodiscard]] std::string format_csv(const core::StationTable& table);

/// What the rows of a series say of it besides its times and values, as their
/// cells read: rows with one key cannot be told apart.
struct CsvRowKey {
  std::string station;
  std::string quantity;
  /// Empty without one.
  std::string unit;
  std::optional<core::VerticalDatum> datum;
  friend auto operator<=>(const CsvRowKey&, const CsvRowKey&) = default;
};
[[nodiscard]] CsvRowKey csv_row_key(const core::StationKey& station,
                                    const core::SeriesMeta& meta);

/// Several tables in one CSV (a compare export: one table per export column
/// key): the header once, then each table's rows as format_csv writes them,
/// table by table. With no tables the text is the header line alone;
/// format_csv(table) is this over the one table.
///
/// Precondition: no two of the tables' columns have one csv_row_key (which
/// view::plan_export sees to). Every row names its own station,
/// quantity, unit and datum, so the rows then read back unambiguously; two
/// such tables would interleave one series' rows with another's. Checked by
/// an assert in debug builds.
[[nodiscard]] std::string format_csv(
    std::span<const core::StationTable> tables);

/// format_csv, written atomically (write_file_atomic) without building the
/// whole text in memory first. `stop` is checked between the 64 KiB chunks
/// and before the rename: a stop is Cancelled, with the target as it was.
[[nodiscard]] std::expected<void, Error> write_csv(
    const std::filesystem::path& path, const core::StationTable& table,
    const StopToken& stop = {});

/// The tables' format_csv, written atomically and streamed (and stopped) as
/// write_csv of one table.
[[nodiscard]] std::expected<void, Error> write_csv(
    const std::filesystem::path& path,
    std::span<const core::StationTable> tables, const StopToken& stop = {});

/// Daily values (decision 34) as CSV: the same format, except that a day is
/// not an instant, so the time column is `date` (`YYYY-MM-DD`, the station's
/// local calendar day, years as `time_utc`'s) in place of `time_utc`, and two
/// columns follow `datum`: `statistic` (the USGS code, "00003") and
/// `sublocation` (empty when none). Rows by element, in the given order,
/// then day.
///
///   station_id,station_name,date,quantity,value,status,unit,datum,statistic,sublocation
///   USGS-01646500,Site,2024-01-01,discharge,350.000000,value,ft3/s,,00003,
///   USGS-02431011,Lock,2024-01-01,water_level,2.500000,value,ft,STND,00001,Tailwater
///
/// No element is the header line alone.
[[nodiscard]] std::string format_csv(std::span<const DailyAtStation> stations);

/// format_csv of daily values, written atomically, streamed (and stopped)
/// as write_csv.
[[nodiscard]] std::expected<void, Error> write_csv(
    const std::filesystem::path& path, std::span<const DailyAtStation> stations,
    const StopToken& stop = {});

}  // namespace mov::io
