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

#include "mov/cli/describe.hpp"
#include "mov/core/ascii.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/detail/text.hpp"
#include "mov/io/station_netcdf.hpp"

namespace mov::cli {

std::optional<StationIndices> StationIndices::make(
    std::vector<std::size_t> indices) {
  std::vector<std::size_t> sorted = indices;
  std::ranges::sort(sorted);
  if (std::ranges::adjacent_find(sorted) != sorted.end()) {
    return std::nullopt;
  }
  return StationIndices{std::move(indices)};
}

namespace {

using Usage = std::unexpected<UsageError>;

// ---- scanning ---------------------------------------------------------------

enum class Arity : std::uint8_t { flag, value };

struct OptionSpec {
  std::string_view name;
  Arity arity;
};

/// A v4 spelling and what replaces it.
struct LegacySpelling {
  std::string_view name;
  std::string_view replacement;
};

struct CommandSpec {
  std::string_view word;
  HelpTopic topic;
  std::span<const OptionSpec> options;
  std::span<const LegacySpelling> legacy;
};

// Every command takes these.
constexpr std::array common_options{
    OptionSpec{.name = "--diagnostics", .arity = Arity::value},
    OptionSpec{.name = "--quiet", .arity = Arity::flag},
};

constexpr std::array convert_options{
    OptionSpec{.name = "--output", .arity = Arity::value},
    OptionSpec{.name = "--format", .arity = Arity::value},
    OptionSpec{.name = "--stations", .arity = Arity::value},
    OptionSpec{.name = "--crs", .arity = Arity::value},
    OptionSpec{.name = "--cold-start", .arity = Arity::value},
    OptionSpec{.name = "--station-file", .arity = Arity::value},
    OptionSpec{.name = "--kind", .arity = Arity::value},
    OptionSpec{.name = "--variable", .arity = Arity::value},
    OptionSpec{.name = "--layer", .arity = Arity::value},
};

constexpr std::array hwm_stats_options{
    OptionSpec{.name = "--units", .arity = Arity::value},
    OptionSpec{.name = "--through-origin", .arity = Arity::flag},
    OptionSpec{.name = "--breaks", .arity = Arity::value},
    OptionSpec{.name = "--format", .arity = Arity::value},
};

// MetOceanHWMStats (docs/providers-design.md section 9.4).
constexpr std::array hwm_stats_legacy{
    LegacySpelling{.name = "-f",
                   .replacement = "give the file as the argument: "
                                  "metocean-data hwm-stats FILE"},
    LegacySpelling{.name = "--filename",
                   .replacement = "give the file as the argument: "
                                  "metocean-data hwm-stats FILE"},
    LegacySpelling{.name = "-z", .replacement = "use --through-origin"},
};

constexpr std::array<CommandSpec, 2> commands{
    CommandSpec{.word = "convert",
                .topic = HelpTopic::convert,
                .options = convert_options,
                .legacy = {}},
    CommandSpec{.word = "hwm-stats",
                .topic = HelpTopic::hwm_stats,
                .options = hwm_stats_options,
                .legacy = hwm_stats_legacy},
};

/// One option as given: its long name and its value, if it takes one.
struct Given {
  std::string_view name;
  std::string_view value;
};

/// The arguments of a command, sorted into options and positionals.
struct Scanned {
  std::vector<std::string_view> positionals;
  std::vector<Given> options;

  [[nodiscard]] std::optional<std::string_view> value(
      std::string_view name) const {
    const auto it = std::ranges::find(options, name, &Given::name);
    return it == options.end() ? std::nullopt
                               : std::optional<std::string_view>{it->value};
  }
  [[nodiscard]] bool has(std::string_view name) const {
    return std::ranges::find(options, name, &Given::name) != options.end();
  }
};

/// The long name of a short option, or the argument itself.
std::string_view long_name(std::string_view arg) {
  if (arg == "-o") {
    return "--output";
  }
  if (arg == "-h") {
    return "--help";
  }
  return arg;
}

std::optional<OptionSpec> find_option(const CommandSpec& command,
                                      std::string_view name) {
  for (const auto table :
       {std::span<const OptionSpec>{common_options}, command.options}) {
    const auto it = std::ranges::find(table, name, &OptionSpec::name);
    if (it != table.end()) {
      return *it;
    }
  }
  return std::nullopt;
}

UsageError unknown(const CommandSpec& command, std::string_view name) {
  const auto legacy =
      std::ranges::find(command.legacy, name, &LegacySpelling::name);
  if (legacy != command.legacy.end()) {
    return UsageError{.code = UsageErrc::legacy_option,
                      .subject = std::string{name},
                      .expected = std::string{legacy->replacement},
                      .topic = command.topic};
  }
  return UsageError{.code = UsageErrc::unknown_option,
                    .subject = std::string{name},
                    .topic = command.topic};
}

UsageError usage(UsageErrc code, const CommandSpec& command,
                 std::string_view subject, std::string_view expected = {}) {
  return UsageError{.code = code,
                    .subject = std::string{subject},
                    .expected = std::string{expected},
                    .topic = command.topic};
}

/// The option at `args[i]` (an argument that starts with `-` and is not `-`),
/// with its value; advances `i` past what it used.
std::expected<Given, UsageError> scan_option(
    const CommandSpec& command, std::span<const std::string_view> args,
    std::size_t& i) {
  const std::string_view arg = args[i];
  const std::size_t equals =
      arg.starts_with("--") ? arg.find('=') : std::string_view::npos;
  const std::string_view name = long_name(arg.substr(0, equals));
  const auto spec = find_option(command, name);
  if (not spec) {
    return Usage{unknown(command, arg.substr(0, equals))};
  }
  if (spec->arity == Arity::flag) {
    if (equals != std::string_view::npos) {
      return Usage{usage(UsageErrc::unexpected_value, command, name)};
    }
    return Given{.name = spec->name, .value = {}};
  }
  if (equals != std::string_view::npos) {
    return Given{.name = spec->name, .value = arg.substr(equals + 1)};
  }
  if (i + 1 >= args.size()) {
    return Usage{usage(UsageErrc::missing_value, command, name)};
  }
  ++i;
  return Given{.name = spec->name, .value = args[i]};
}

bool is_option(std::string_view arg) {
  return arg.size() > 1 and arg.front() == '-';
}

std::expected<Scanned, UsageError> scan(
    const CommandSpec& command, std::span<const std::string_view> args) {
  Scanned out;
  bool options_ended = false;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string_view arg = args[i];
    if (options_ended or not is_option(arg)) {
      out.positionals.push_back(arg);
      continue;
    }
    if (arg == "--") {
      options_ended = true;
      continue;
    }
    auto given = scan_option(command, args, i);
    if (not given) {
      return Usage{std::move(given).error()};
    }
    if (out.has(given->name)) {
      return Usage{usage(UsageErrc::repeated_option, command, given->name)};
    }
    out.options.push_back(*given);
  }
  return out;
}

/// `--help` or `-h` among the options (before any `--`).
bool asks_for_help(std::span<const std::string_view> args) {
  for (const std::string_view arg : args) {
    if (arg == "--") {
      return false;
    }
    if (arg == "--help" or arg == "-h") {
      return true;
    }
  }
  return false;
}

// ---- values -----------------------------------------------------------------

UsageError bad_value(const CommandSpec& command, std::string_view option,
                     std::string_view value, std::string_view expected) {
  return UsageError{.code = UsageErrc::bad_value,
                    .subject = std::string{option},
                    .expected = std::string{expected},
                    .value = std::string{value},
                    .topic = command.topic};
}

/// `value` as one of `names`, whose index is the enumerator.
template <class E, std::size_t N>
std::expected<E, UsageError> one_of(
    const CommandSpec& command, std::string_view option, std::string_view value,
    const std::array<std::string_view, N>& names, std::string_view expected) {
  const auto it = std::ranges::find(names, value);
  if (it == names.end()) {
    return Usage{bad_value(command, option, value, expected)};
  }
  return static_cast<E>(it - names.begin());
}

std::optional<std::size_t> parse_index(std::string_view text) {
  std::size_t value{};
  const auto [end, ec] =
      std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc{} or end != text.data() + text.size() or text.empty()) {
    return std::nullopt;
  }
  return value;
}

std::vector<std::string_view> split_commas(std::string_view text) {
  std::vector<std::string_view> parts;
  for (const auto part : std::views::split(text, ',')) {
    parts.emplace_back(part.begin(), part.end());
  }
  return parts;
}

std::expected<StationChoice, UsageError> parse_stations(
    const CommandSpec& command, std::string_view value) {
  constexpr std::string_view expected =
      "'all' or distinct 0-based indices such as 0,3,7";
  if (value == "all") {
    return StationChoice{io::AllStations{}};
  }
  if (value.empty()) {
    return Usage{bad_value(command, "--stations", value, expected)};
  }
  std::vector<std::size_t> indices;
  for (const std::string_view part : split_commas(value)) {
    const auto index = parse_index(part);
    if (not index) {
      return Usage{bad_value(command, "--stations", value, expected)};
    }
    indices.push_back(*index);
  }
  auto distinct = StationIndices::make(std::move(indices));
  if (not distinct) {
    return Usage{bad_value(command, "--stations", value,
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
    return Usage{bad_value(command, "--crs", value, expected)};
  }
  const auto code = io::detail::parse_int<int>(value.substr(prefix.size()));
  const auto epsg = code ? core::Epsg::make(*code)
                         : std::unexpected{core::EpsgError::not_positive};
  if (not epsg) {
    return Usage{bad_value(command, "--crs", value, expected)};
  }
  return *epsg;
}

std::expected<core::Time, UsageError> parse_time(const CommandSpec& command,
                                                 std::string_view option,
                                                 std::string_view value) {
  const auto time = core::parse_utc_datetime(value);
  if (time) {
    return *time;
  }
  // v4's yyyyMMddhhmmss, which it read as local time.
  const bool v4_form =
      value.size() == 14 and std::ranges::all_of(value, core::ascii::is_digit);
  return Usage{bad_value(
      command, option, value,
      v4_form ? "an ISO 8601 UTC time such as 2026-09-01T00:00:00Z (v4's "
                "yyyyMMddhhmmss, which v4 read as local time, is not "
                "accepted)"
              : "an ISO 8601 UTC time such as 2026-09-01T00:00:00Z")};
}

constexpr std::array<std::string_view, 4> kind_names{"elevation", "velocity",
                                                     "pressure", "wind"};
static_assert(static_cast<std::size_t>(io::AdcircKind::wind) + 1 ==
              kind_names.size());

std::expected<io::AdcircKind, UsageError> parse_kind(const CommandSpec& command,
                                                     std::string_view value) {
  return one_of<io::AdcircKind>(
      command, "--kind", value, kind_names,
      "elevation (fort.61), velocity (fort.62), pressure (fort.71) or wind "
      "(fort.72)");
}

std::expected<std::size_t, UsageError> parse_layer(const CommandSpec& command,
                                                   std::string_view value) {
  const auto layer = parse_index(value);
  if (not layer or *layer == 0) {
    return Usage{
        bad_value(command, "--layer", value, "a layer number, counted from 1")};
  }
  return *layer;
}

/// The value of an option that names a file or a variable: not empty.
std::expected<std::string_view, UsageError> non_empty(
    const CommandSpec& command, std::string_view option,
    std::string_view value) {
  if (value.empty()) {
    return Usage{bad_value(command, option, value, "a non-empty value")};
  }
  return value;
}

std::filesystem::path to_path(std::string_view text) {
  return std::filesystem::path{std::string{text}};
}

/// Parses the option's value into `field` when the option was given.
template <class T, class Parse>
std::expected<void, UsageError> assign(std::optional<T>& field,
                                       const Scanned& scanned,
                                       std::string_view option, Parse parse) {
  const auto value = scanned.value(option);
  if (not value) {
    return {};
  }
  auto parsed = parse(*value);
  if (not parsed) {
    return Usage{std::move(parsed).error()};
  }
  field = T{*std::move(parsed)};
  return {};
}

DiagnosticsOptions diagnostics_of(const Scanned& scanned) {
  return DiagnosticsOptions{.format = scanned.value("--diagnostics") == "json"
                                          ? DiagnosticsFormat::json
                                          : DiagnosticsFormat::text,
                            .verbosity = scanned.has("--quiet")
                                             ? Verbosity::quiet
                                             : Verbosity::normal};
}

std::expected<DiagnosticsOptions, UsageError> parse_diagnostics(
    const CommandSpec& command, const Scanned& scanned) {
  const auto value = scanned.value("--diagnostics");
  if (value and *value != "text" and *value != "json") {
    return Usage{bad_value(command, "--diagnostics", *value, "text or json")};
  }
  return diagnostics_of(scanned);
}

/// The one positional argument of a command.
std::expected<std::filesystem::path, UsageError> the_input(
    const CommandSpec& command, const Scanned& scanned, std::string_view name,
    std::string_view what) {
  if (scanned.positionals.empty()) {
    return Usage{usage(UsageErrc::missing_argument, command, name, what)};
  }
  if (scanned.positionals.size() > 1) {
    return Usage{
        usage(UsageErrc::extra_argument, command, scanned.positionals[1])};
  }
  if (scanned.positionals.front().empty()) {
    return Usage{bad_value(command, name, "", "a file name")};
  }
  return to_path(scanned.positionals.front());
}

// ---- convert ----------------------------------------------------------------

constexpr std::array<std::string_view, 4> output_format_names{"netcdf", "imeds",
                                                              "csv", "json"};
static_assert(static_cast<std::size_t>(OutputFormat::json) + 1 ==
              output_format_names.size());

std::optional<OutputFormat> format_of_extension(
    const std::filesystem::path& path) {
  constexpr std::array<std::string_view, 4> extensions{".nc", ".imeds", ".csv",
                                                       ".json"};
  static_assert(extensions.size() == output_format_names.size());
  std::string extension = path.extension().string();
  std::ranges::transform(extension, extension.begin(), core::ascii::to_lower);
  const auto it = std::ranges::find(extensions, extension);
  if (it == extensions.end()) {
    return std::nullopt;
  }
  return static_cast<OutputFormat>(it - extensions.begin());
}

std::optional<TextFormat> text_format(OutputFormat format) {
  switch (format) {
    case OutputFormat::netcdf:
      return std::nullopt;
    case OutputFormat::imeds:
      return TextFormat::imeds;
    case OutputFormat::csv:
      return TextFormat::csv;
    case OutputFormat::json:
      return TextFormat::json;
  }
  std::unreachable();  // the switch is total
}

std::expected<Output, UsageError> stdout_output(
    const CommandSpec& command, std::optional<OutputFormat> format) {
  if (not format) {
    return Usage{usage(UsageErrc::format_mismatch, command, "-",
                       "standard output needs --format imeds, csv or json")};
  }
  const auto text = text_format(*format);
  if (not text) {
    return Usage{usage(UsageErrc::format_mismatch, command, "-",
                       "station netCDF is binary and cannot go to standard "
                       "output; write it to a file")};
  }
  return Output{StdoutOutput{.format = *text}};
}

std::expected<Output, UsageError> file_output(
    const CommandSpec& command, std::string_view target,
    std::optional<OutputFormat> format) {
  std::filesystem::path path = to_path(target);
  const std::optional<OutputFormat> by_extension = format_of_extension(path);
  if (format and by_extension and *format != *by_extension) {
    return Usage{
        usage(UsageErrc::format_mismatch, command, target,
              std::format(
                  "the extension says {} and --format says {}",
                  output_format_names[static_cast<std::size_t>(*by_extension)],
                  output_format_names[static_cast<std::size_t>(*format)]))};
  }
  const std::optional<OutputFormat> chosen = format ? format : by_extension;
  if (not chosen) {
    return Usage{usage(UsageErrc::format_mismatch, command, target,
                       "the extension names no format (.nc, .imeds, .csv, "
                       ".json); give --format netcdf, imeds, csv or json")};
  }
  return Output{FileOutput{.path = std::move(path), .format = *chosen}};
}

std::expected<Output, UsageError> parse_output(const CommandSpec& command,
                                               const Scanned& scanned) {
  const auto target = scanned.value("--output");
  if (not target) {
    return Usage{usage(UsageErrc::missing_argument, command, "-o/--output",
                       "where to write: a file, or - for standard output")};
  }
  if (target->empty()) {
    return Usage{bad_value(command, "--output", "", "a file name, or -")};
  }
  std::optional<OutputFormat> format;
  const auto parsed = assign(format, scanned, "--format", [&](auto v) {
    return one_of<OutputFormat>(command, "--format", v, output_format_names,
                                "netcdf, imeds, csv or json");
  });
  if (not parsed) {
    return Usage{parsed.error()};
  }
  return *target == "-" ? stdout_output(command, format)
                        : file_output(command, *target, format);
}

/// The options of convert after the input and the output, in the order of
/// the help text; the first that does not parse is the error.
std::expected<ConvertCommand, UsageError> convert_options_of(
    const CommandSpec& command, const Scanned& scanned, ConvertCommand out) {
  return assign(out.stations, scanned, "--stations",
                [&](auto v) { return parse_stations(command, v); })
      .and_then([&] {
        return assign(out.crs, scanned, "--crs",
                      [&](auto v) { return parse_crs(command, v); });
      })
      .and_then([&] {
        return assign(out.cold_start, scanned, "--cold-start", [&](auto v) {
          return parse_time(command, "--cold-start", v);
        });
      })
      .and_then([&] {
        return assign(out.station_file, scanned, "--station-file", [&](auto v) {
          return non_empty(command, "--station-file", v).transform(to_path);
        });
      })
      .and_then([&] {
        return assign(out.kind, scanned, "--kind",
                      [&](auto v) { return parse_kind(command, v); });
      })
      .and_then([&] {
        return assign(out.variable, scanned, "--variable", [&](auto v) {
          return non_empty(command, "--variable", v);
        });
      })
      .and_then([&] {
        return assign(out.layer, scanned, "--layer",
                      [&](auto v) { return parse_layer(command, v); });
      })
      .transform([&] { return std::move(out); });
}

std::expected<Action, UsageError> to_convert(const CommandSpec& command,
                                             const Scanned& scanned) {
  auto input = the_input(command, scanned, "IN", "the file to convert");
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

std::expected<core::LengthUnit, UsageError> parse_units(
    const CommandSpec& command, const Scanned& scanned) {
  const auto value = scanned.value("--units");
  if (not value) {
    return Usage{usage(UsageErrc::missing_argument, command, "--units",
                       "ft or m, the unit of the file's elevations (the file "
                       "does not say)")};
  }
  if (*value == "ft") {
    return core::LengthUnit::foot;
  }
  if (*value == "m") {
    return core::LengthUnit::meter;
  }
  return Usage{bad_value(command, "--units", *value, "ft or m")};
}

std::expected<core::ErrorClasses, UsageError> parse_breaks(
    const CommandSpec& command, std::string_view value, core::LengthUnit unit) {
  constexpr std::string_view expected =
      "seven increasing numbers in --units, such as -1.5,-1,-0.5,0,0.5,1,1.5";
  const std::vector<std::string_view> parts = split_commas(value);
  core::ErrorClasses::Breaks breaks{};
  if (parts.size() != breaks.size()) {
    return Usage{bad_value(command, "--breaks", value, expected)};
  }
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const auto number = io::detail::parse_double(parts[i]);
    if (not number) {
      return Usage{bad_value(command, "--breaks", value, expected)};
    }
    breaks[i] = core::Length::in(*number, unit);
  }
  auto classes = core::ErrorClasses::make(breaks);
  if (not classes) {
    return Usage{
        bad_value(command, "--breaks", value, describe(classes.error()))};
  }
  return *classes;
}

std::expected<core::ErrorClasses, UsageError> classes_of(
    const CommandSpec& command, const Scanned& scanned, core::LengthUnit unit) {
  const auto value = scanned.value("--breaks");
  if (value) {
    return parse_breaks(command, *value, unit);
  }
  return unit == core::LengthUnit::foot ? core::ErrorClasses::feet_default()
                                        : core::ErrorClasses::meters_default();
}

std::expected<Action, UsageError> to_hwm_stats(const CommandSpec& command,
                                               const Scanned& scanned) {
  auto input = the_input(command, scanned, "FILE", "the high-water-mark file");
  if (not input) {
    return Usage{std::move(input).error()};
  }
  const auto unit = parse_units(command, scanned);
  if (not unit) {
    return Usage{unit.error()};
  }
  auto classes = classes_of(command, scanned, *unit);
  if (not classes) {
    return Usage{std::move(classes).error()};
  }
  constexpr std::array<std::string_view, 2> report_names{"text", "json"};
  const auto format =
      scanned.value("--format")
          .transform([&](std::string_view v) {
            return one_of<ReportFormat>(command, "--format", v, report_names,
                                        "text or json");
          })
          .value_or(ReportFormat::text);
  if (not format) {
    return Usage{format.error()};
  }
  return Action{
      HwmStatsCommand{.input = *std::move(input),
                      .unit = *unit,
                      .intercept = scanned.has("--through-origin")
                                       ? core::Intercept::through_origin
                                       : core::Intercept::free,
                      .classes = *classes,
                      .format = *format}};
}

// ---- the command ------------------------------------------------------------

std::expected<Command, UsageError> command_of(
    const CommandSpec& command, std::span<const std::string_view> args) {
  if (asks_for_help(args)) {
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
  auto action = command.topic == HelpTopic::convert
                    ? to_convert(command, *scanned)
                    : to_hwm_stats(command, *scanned);
  return std::move(action).transform([&](Action a) {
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
  if (first == "--help" or first == "-h") {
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
  for (std::size_t i = 0; i < args.size(); ++i) {
    const bool json = args[i] == "--diagnostics=json" or
                      (args[i] == "--diagnostics" and i + 1 < args.size() and
                       args[i + 1] == "json");
    if (json) {
      return DiagnosticsFormat::json;
    }
  }
  return DiagnosticsFormat::text;
}

}  // namespace mov::cli
