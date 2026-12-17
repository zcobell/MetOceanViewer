// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The options of `fetch` and `stations` and their builders (private to the
// CLI; to_command's table names them).

#pragma once

#include <array>
#include <expected>

#include "args.hpp"
#include "mov/cli/command.hpp"
#include "mov/cli/to_command.hpp"

namespace mov::cli::args {

// The selection (fetch and stations).
inline constexpr OptionSpec station_option{.name = "--station",
                                           .arity = Arity::value};
inline constexpr OptionSpec stations_file_option{.name = "--stations-file",
                                                 .arity = Arity::value};
inline constexpr OptionSpec bbox_option{.name = "--bbox",
                                        .arity = Arity::value};
inline constexpr OptionSpec near_option{.name = "--near",
                                        .arity = Arity::value};

// What is fetched.
inline constexpr OptionSpec start_option{.name = "--start",
                                         .arity = Arity::value};
inline constexpr OptionSpec end_option{.name = "--end", .arity = Arity::value};
inline constexpr OptionSpec product_option{.name = "--product",
                                           .arity = Arity::value};
inline constexpr OptionSpec interval_option{.name = "--interval",
                                            .arity = Arity::value};
inline constexpr OptionSpec datum_option{.name = "--datum",
                                         .arity = Arity::value};
inline constexpr OptionSpec parameter_option{.name = "--parameter",
                                             .arity = Arity::value};
inline constexpr OptionSpec series_option{.name = "--series",
                                          .arity = Arity::value};
inline constexpr OptionSpec sublocation_option{.name = "--sublocation",
                                               .arity = Arity::value};
inline constexpr OptionSpec daily_option{.name = "--daily",
                                         .arity = Arity::flag};
inline constexpr OptionSpec statistic_option{.name = "--statistic",
                                             .arity = Arity::value};
inline constexpr OptionSpec column_option{.name = "--column",
                                          .arity = Arity::value};

// How it runs.
inline constexpr OptionSpec catalog_option{.name = "--catalog",
                                           .arity = Arity::value};
inline constexpr OptionSpec partial_option{.name = "--partial",
                                           .arity = Arity::flag};
inline constexpr OptionSpec timeout_option{.name = "--timeout",
                                           .arity = Arity::value};
inline constexpr OptionSpec dry_run_option{.name = "--dry-run",
                                           .arity = Arity::flag};
inline constexpr OptionSpec api_key_file_option{.name = "--api-key-file",
                                                .arity = Arity::value};
inline constexpr OptionSpec max_samples_option{.name = "--max-samples",
                                               .arity = Arity::value};
/// `--progress` alone is `--progress=auto`.
inline constexpr OptionSpec progress_option{
    .name = "--progress", .arity = Arity::optional_value, .bare = "auto"};
inline constexpr OptionSpec record_cassette_option{.name = "--record-cassette",
                                                   .arity = Arity::value};

// stations
inline constexpr OptionSpec provider_option{.name = "--provider",
                                            .arity = Arity::value};
inline constexpr OptionSpec type_option{.name = "--type",
                                        .arity = Arity::value};

inline constexpr std::array fetch_option_table{station_option,
                                               stations_file_option,
                                               bbox_option,
                                               near_option,
                                               type_option,
                                               start_option,
                                               end_option,
                                               product_option,
                                               interval_option,
                                               datum_option,
                                               parameter_option,
                                               series_option,
                                               sublocation_option,
                                               daily_option,
                                               statistic_option,
                                               column_option,
                                               catalog_option,
                                               partial_option,
                                               timeout_option,
                                               dry_run_option,
                                               api_key_file_option,
                                               max_samples_option,
                                               record_cassette_option,
                                               progress_option,
                                               output_option,
                                               format_option,
                                               units_option};

inline constexpr std::array stations_option_table{
    provider_option,       station_option, stations_file_option,
    bbox_option,           near_option,    type_option,
    format_option,         catalog_option, output_option,
    partial_option,        timeout_option, api_key_file_option,
    record_cassette_option};

// MetOceanData's spellings (docs/providers-design.md section 9.4).
inline constexpr std::array fetch_legacy_table{
    LegacySpelling{.name = "-s",
                   .replacement = "name the provider: fetch coops|usgs|ndbc"},
    LegacySpelling{.name = "--service",
                   .replacement = "name the provider: fetch coops|usgs|ndbc"},
    LegacySpelling{.name = "--boundingbox", .replacement = "use --bbox"},
    LegacySpelling{.name = "--nearest", .replacement = "use --near"},
    LegacySpelling{.name = "--list", .replacement = "use --stations-file"},
    LegacySpelling{.name = "--show",
                   .replacement = "use 'metocean-data stations list'"},
    LegacySpelling{.name = "-b",
                   .replacement = "use --start, an ISO 8601 UTC time"},
    LegacySpelling{.name = "-e",
                   .replacement = "use --end, an ISO 8601 UTC time "
                                  "(exclusive)"},
    LegacySpelling{.name = "-p", .replacement = "use --product NAME"},
    LegacySpelling{.name = "-d", .replacement = "use --datum NAME"},
    LegacySpelling{.name = "--vdatum",
                   .replacement = "removed: only the datums CO-OPS serves "
                                  "are offered"},
};

[[nodiscard]] std::expected<Action, UsageError> to_fetch(
    const CommandSpec& command, const Scanned& scanned);

[[nodiscard]] std::expected<Action, UsageError> to_stations(
    const CommandSpec& command, const Scanned& scanned);

}  // namespace mov::cli::args
