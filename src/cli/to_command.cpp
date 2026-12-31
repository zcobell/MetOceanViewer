// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/to_command.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "args.hpp"
#include "mov/cli/describe.hpp"
#include "mov/core/ascii.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/time.hpp"
#include "mov/core/traverse.hpp"
#include "mov/core/units.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/detail/text.hpp"
#include "mov/io/station_netcdf.hpp"
#include "network_args.hpp"

namespace mov::cli {

namespace {

using namespace args;

// convert
constexpr OptionSpec stations_option{.name = "--stations",
                                     .arity = Arity::value};
constexpr OptionSpec crs_option{.name = "--crs", .arity = Arity::value};
constexpr OptionSpec station_axes_option{.name = "--station-axes",
                                         .arity = Arity::value};
constexpr OptionSpec cold_start_option{.name = "--cold-start",
                                       .arity = Arity::value};
constexpr OptionSpec station_file_option{.name = "--station-file",
                                         .arity = Arity::value};
constexpr OptionSpec kind_option{.name = "--kind", .arity = Arity::value};
constexpr OptionSpec variable_option{.name = "--variable",
                                     .arity = Arity::value};
constexpr OptionSpec layer_option{.name = "--layer", .arity = Arity::value};
constexpr std::array convert_options{
    output_option,       format_option,     stations_option,     crs_option,
    station_axes_option, cold_start_option, station_file_option, kind_option,
    variable_option,     layer_option};

// hwm-stats (and --format and --units of args.hpp)
constexpr OptionSpec with_intercept_option{.name = "--with-intercept",
                                           .arity = Arity::flag};
constexpr OptionSpec breaks_option{.name = "--breaks", .arity = Arity::value};
constexpr std::array hwm_stats_options{units_option, with_intercept_option,
                                       breaks_option, format_option};

// MetOceanHWMStats (docs/providers-design.md section 9.4).
constexpr std::array hwm_stats_legacy{
    LegacySpelling{.name = "-f",
                   .replacement = "give the file as the argument: "
                                  "metocean-data hwm-stats FILE"},
    LegacySpelling{.name = "--filename",
                   .replacement = "give the file as the argument: "
                                  "metocean-data hwm-stats FILE"},
    LegacySpelling{
        .name = "-z",
        .replacement = "leave it out, the fit goes through the origin"},
};

std::expected<StationChoice, UsageError> parse_stations(
    const CommandSpec& command, std::string_view value) {
  constexpr std::string_view expected =
      "'all' or distinct 0-based indices such as 0,3,7";
  if (value == "all") {
    return StationChoice{io::AllStations{}};
  }
  if (value.empty()) {
    return Usage{bad_value(command, stations_option.name, value, expected)};
  }
  auto indices = core::traverse(split_commas(value), &parse_index);
  if (not indices) {
    return Usage{bad_value(command, stations_option.name, value, expected)};
  }
  auto distinct = StationIndices::make(*std::move(indices));
  if (not distinct) {
    return Usage{bad_value(command, stations_option.name, value,
                           describe(core::SelectionError::duplicate_index))};
  }
  return StationChoice{*std::move(distinct)};
}

std::expected<core::Epsg, UsageError> parse_crs(const CommandSpec& command,
                                                std::string_view value) {
  constexpr std::string_view expected =
      "EPSG:<code>, such as EPSG:4326 for longitude and latitude";
  constexpr std::string_view prefix = "epsg:";
  const bool prefixed =
      value.size() > prefix.size() and
      core::ascii::equal_ignore_case(value.substr(0, prefix.size()), prefix);
  if (not prefixed) {
    return Usage{bad_value(command, crs_option.name, value, expected)};
  }
  const auto code = io::detail::parse_int<int>(value.substr(prefix.size()));
  const auto epsg = code ? core::Epsg::make(*code)
                         : std::unexpected{core::EpsgError::not_positive};
  if (not epsg) {
    return Usage{bad_value(command, crs_option.name, value, expected)};
  }
  return *epsg;
}

constexpr std::array<std::string_view, 6> kind_names{
    "elevation", "velocity", "pressure",
    "wind",      "ice",      "water-level-correction"};
static_assert(static_cast<std::size_t>(io::AdcircKind::water_level_correction) +
                  1 ==
              kind_names.size());

std::expected<io::AdcircKind, UsageError> parse_kind(const CommandSpec& command,
                                                     std::string_view value) {
  return one_of<io::AdcircKind>(
      command, kind_option.name, value, kind_names,
      "elevation (fort.61), velocity (fort.62), pressure (fort.71), wind "
      "(fort.72), ice (fort.91) or water-level-correction "
      "(dynamicWaterlevelCorrection.61)");
}

std::expected<io::AxisOrder, UsageError> parse_station_axes(
    const CommandSpec& command, std::string_view value) {
  constexpr std::array<std::string_view, 3> names{"automatic", "as-written",
                                                  "exchanged"};
  static_assert(static_cast<std::size_t>(io::AxisOrder::exchanged) + 1 ==
                names.size());
  return one_of<io::AxisOrder>(
      command, station_axes_option.name, value, names,
      "automatic, as-written (x is the longitude) or exchanged (y is)");
}

std::expected<std::size_t, UsageError> parse_layer(const CommandSpec& command,
                                                   std::string_view value) {
  const auto layer = parse_index(value);
  if (not layer or *layer == 0) {
    return Usage{bad_value(command, layer_option.name, value,
                           "a layer number, counted from 1")};
  }
  return *layer;
}

// ---- convert ----------------------------------------------------------------

/// The options of convert after the input and the output, in the order of
/// the help text; the first that does not parse is the error.
std::expected<ConvertCommand, UsageError> convert_options_of(
    const CommandSpec& command, const Scanned& scanned, ConvertCommand out) {
  if (auto r = assign(out.stations, scanned, stations_option,
                      [&](auto v) { return parse_stations(command, v); });
      not r) {
    return Usage{r.error()};
  }
  if (auto r = assign(out.crs, scanned, crs_option,
                      [&](auto v) { return parse_crs(command, v); });
      not r) {
    return Usage{r.error()};
  }
  if (auto r = assign(out.station_axes, scanned, station_axes_option,
                      [&](auto v) { return parse_station_axes(command, v); });
      not r) {
    return Usage{r.error()};
  }
  if (auto r = assign(out.cold_start, scanned, cold_start_option,
                      [&](auto v) {
                        return parse_time(command, cold_start_option.name, v);
                      });
      not r) {
    return Usage{r.error()};
  }
  if (auto r = assign(out.station_file, scanned, station_file_option,
                      [&](auto v) {
                        return non_empty(command, station_file_option.name, v)
                            .transform(to_path);
                      });
      not r) {
    return Usage{r.error()};
  }
  if (auto r = assign(out.kind, scanned, kind_option,
                      [&](auto v) { return parse_kind(command, v); });
      not r) {
    return Usage{r.error()};
  }
  if (auto r = assign(
          out.variable, scanned, variable_option,
          [&](auto v) { return non_empty(command, variable_option.name, v); });
      not r) {
    return Usage{r.error()};
  }
  if (auto r = assign(out.layer, scanned, layer_option,
                      [&](auto v) { return parse_layer(command, v); });
      not r) {
    return Usage{r.error()};
  }
  return out;
}

std::expected<Action, UsageError> to_convert(const CommandSpec& command,
                                             const Scanned& scanned) {
  auto input = single_positional(command, scanned, "IN", "the file to convert");
  if (not input) {
    return Usage{std::move(input).error()};
  }
  auto output = parse_output(command, scanned);
  if (not output) {
    return Usage{std::move(output).error()};
  }
  return convert_options_of(command, scanned,
                            ConvertCommand{.input = *std::move(input),
                                           .output = *std::move(output)})
      .transform([](ConvertCommand c) { return Action{std::move(c)}; });
}

// ---- hwm-stats --------------------------------------------------------------

std::expected<core::LengthUnit, UsageError> parse_elevation_unit(
    const CommandSpec& command, const Scanned& scanned) {
  const auto value = scanned.value(units_option);
  if (not value) {
    return Usage{usage(UsageErrc::missing_argument, command, units_option.name,
                       "ft or m, the unit of the file's elevations (the file "
                       "does not say)")};
  }
  if (*value == "ft") {
    return core::LengthUnit::foot;
  }
  if (*value == "m") {
    return core::LengthUnit::meter;
  }
  return Usage{bad_value(command, units_option.name, *value, "ft or m")};
}

std::expected<ClassBreaks, UsageError> parse_breaks(const CommandSpec& command,
                                                    std::string_view value,
                                                    core::LengthUnit unit) {
  constexpr std::string_view expected =
      "seven increasing numbers in --units, such as -1.5,-1,-0.5,0,0.5,1,1.5";
  const std::vector<std::string_view> parts = split_commas(value);
  ClassBreaks::Values values{};
  if (parts.size() != values.size()) {
    return Usage{bad_value(command, breaks_option.name, value, expected)};
  }
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const auto number = io::detail::parse_double(parts[i]);
    if (not number) {
      return Usage{bad_value(command, breaks_option.name, value, expected)};
    }
    values[i] = *number;
  }
  auto breaks = ClassBreaks::make(values, unit);
  if (not breaks) {
    return Usage{bad_value(command, breaks_option.name, value,
                           describe(breaks.error()))};
  }
  return *std::move(breaks);
}

std::expected<ClassBreaks, UsageError> breaks_of(const CommandSpec& command,
                                                 const Scanned& scanned,
                                                 core::LengthUnit unit) {
  const auto value = scanned.value(breaks_option);
  if (value) {
    return parse_breaks(command, *value, unit);
  }
  return ClassBreaks::default_for(unit);
}

std::expected<Action, UsageError> to_hwm_stats(const CommandSpec& command,
                                               const Scanned& scanned) {
  auto input =
      single_positional(command, scanned, "FILE", "the high-water-mark file");
  if (not input) {
    return Usage{std::move(input).error()};
  }
  const auto unit = parse_elevation_unit(command, scanned);
  if (not unit) {
    return Usage{unit.error()};
  }
  auto breaks = breaks_of(command, scanned, *unit);
  if (not breaks) {
    return Usage{std::move(breaks).error()};
  }
  constexpr std::array<std::string_view, 2> report_names{"text", "json"};
  const auto format =
      one_of<ReportFormat>(command, format_option.name,
                           scanned.value(format_option).value_or("text"),
                           report_names, "text or json");
  if (not format) {
    return Usage{format.error()};
  }
  return Action{
      HwmStatsCommand{.input = *std::move(input),
                      .unit = *unit,
                      .intercept = scanned.has(with_intercept_option)
                                       ? core::Intercept::free
                                       : core::Intercept::through_origin,
                      .breaks = *std::move(breaks),
                      .format = *format}};
}

// ---- the commands -----------------------------------------------------------

constexpr std::array<CommandSpec, 4> commands{
    CommandSpec{.word = "convert",
                .topic = HelpTopic::convert,
                .options = convert_options,
                .legacy = {},
                .build = to_convert},
    CommandSpec{.word = "hwm-stats",
                .topic = HelpTopic::hwm_stats,
                .options = hwm_stats_options,
                .legacy = hwm_stats_legacy,
                .build = to_hwm_stats},
    CommandSpec{.word = "fetch",
                .topic = HelpTopic::fetch,
                .options = fetch_option_table,
                .legacy = fetch_legacy_table,
                .build = to_fetch},
    CommandSpec{.word = "stations",
                .topic = HelpTopic::stations,
                .options = stations_option_table,
                .legacy = {},
                .build = to_stations},
};

std::expected<Command, UsageError> command_of(
    const CommandSpec& command, std::span<const std::string_view> args) {
  if (asks_for_help(command, args)) {
    return Command{.action = ShowHelp{.topic = command.topic}};
  }
  const auto scanned = scan(command, args);
  if (not scanned) {
    return Usage{scanned.error()};
  }
  const auto diagnostics = parse_diagnostics(command, *scanned);
  if (not diagnostics) {
    return Usage{diagnostics.error()};
  }
  return command.build(command, *scanned).transform([&](Action a) {
    return Command{.action = std::move(a), .diagnostics = *diagnostics};
  });
}

}  // namespace

std::expected<Command, UsageError> to_command(
    std::span<const std::string_view> args) {
  if (args.empty()) {
    return Usage{UsageError{.code = UsageErrc::missing_command}};
  }
  const std::string_view first = args.front();
  if (first == help_option.name or first == "-h") {
    return Command{.action = ShowHelp{.topic = HelpTopic::general}};
  }
  if (first == "--version") {
    return Command{.action = ShowVersion{}};
  }
  const auto command = std::ranges::find(commands, first, &CommandSpec::word);
  if (command == commands.end()) {
    return Usage{UsageError{.code = is_option(first)
                                        ? UsageErrc::unknown_option
                                        : UsageErrc::unknown_command,
                            .subject = std::string{first}}};
  }
  return command_of(*command, args.subspan(1));
}

std::string_view kind_token(io::AdcircKind kind) noexcept {
  return kind_names[static_cast<std::size_t>(kind)];
}

DiagnosticsFormat requested_diagnostics(
    std::span<const std::string_view> args) noexcept {
  const auto asks_for_json = [](std::string_view option,
                                std::string_view value) {
    return option == diagnostics_option.name and value == "json";
  };
  const bool json =
      std::ranges::contains(args, std::string_view{"--diagnostics=json"}) or
      std::ranges::adjacent_find(args, asks_for_json) != args.end();
  return json ? DiagnosticsFormat::json : DiagnosticsFormat::text;
}

}  // namespace mov::cli
