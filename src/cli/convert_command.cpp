// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// `metocean-data convert`: detect the input, read it with its io reader,
// write the table in the format asked for (docs/cli.md).

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "command_result.hpp"
#include "mov/cli/command.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station_table.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/csv_export.hpp"
#include "mov/io/dflow.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/series_json.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/io/text_file.hpp"

namespace mov::cli {

namespace {

/// Why a convert stopped before writing: the command line does not fit the
/// input (exit 2), or reading failed (exit 1).
using Failure = std::variant<UsageError, io::Error>;
using Table = io::Read<core::StationTable>;
using Loaded = std::expected<Table, Failure>;

UsageError convert_usage(UsageErrc code, std::string_view subject,
                         std::string expected, std::string value = {}) {
  return UsageError{.code = code,
                    .subject = std::string{subject},
                    .expected = std::move(expected),
                    .value = std::move(value),
                    .topic = HelpTopic::convert};
}

std::unexpected<Failure> fail(UsageError error) {
  return std::unexpected{Failure{std::move(error)}};
}

// ---- which options each kind of input takes ---------------------------------

/// The kinds of input convert reads, as the rules below tell them apart.
enum class InputKind : std::uint8_t {
  station_netcdf,
  adcirc_netcdf,
  adcirc_ascii,
  dflow,
  imeds
};
constexpr std::array<std::string_view, 5> input_kind_names{
    "station netCDF", "ADCIRC netCDF output", "ADCIRC ASCII output",
    "a D-Flow FM history file", "IMEDS"};
static_assert(static_cast<std::size_t>(InputKind::imeds) + 1 ==
              input_kind_names.size());

std::string_view name_of(InputKind kind) {
  return input_kind_names[static_cast<std::size_t>(kind)];
}

enum class Need : std::uint8_t { refused, optional, required };

/// The input options of convert, in the order of the table below.
enum class InputOption : std::uint8_t {
  stations,
  crs,
  cold_start,
  station_file,
  kind,
  variable,
  layer
};

/// One input option: its name, why it is required where it is, and what
/// each InputKind needs of it (in InputKind order).
struct OptionRule {
  // A constructor, so the table below reads as a matrix.
  constexpr OptionRule(InputOption o, std::string_view n, std::string_view r,
                       const std::array<Need, 5>& k) noexcept
      : option{o}, name{n}, reason{r}, need{k} {}
  InputOption option;
  std::string_view name;
  std::string_view reason;
  std::array<Need, 5> need;
};

constexpr Need no = Need::refused;
constexpr Need may = Need::optional;
constexpr Need must = Need::required;

// The one place that says which input takes which option (docs/cli.md §1).
//                         station nc  ADCIRC nc  ADCIRC ASCII  D-Flow  IMEDS
constexpr std::array option_rules{
    OptionRule{
        InputOption::stations, "--stations", "", {may, may, may, may, no}},
    OptionRule{InputOption::crs,
               "--crs",
               "the CRS of the station coordinates, which the file does not "
               "say (EPSG:4326 for longitude and latitude)",
               {no, must, must, must, no}},
    OptionRule{InputOption::cold_start,
               "--cold-start",
               "the start of the model run: the output's times count seconds "
               "from it",
               {no, may, must, no, no}},
    OptionRule{InputOption::station_file,
               "--station-file",
               "the station file of the run (positions and names)",
               {no, no, must, no, no}},
    OptionRule{InputOption::kind,
               "--kind",
               "which output the file is: elevation, velocity, pressure or "
               "wind",
               {no, may, must, no, no}},
    OptionRule{InputOption::variable,
               "--variable",
               "the variable to convert (one of the file's, or a derived one)",
               {no, no, no, must, no}},
    OptionRule{InputOption::layer, "--layer", "", {no, no, no, may, no}},
};

constexpr bool rules_in_order() {
  for (std::size_t i = 0; i < option_rules.size(); ++i) {
    if (static_cast<std::size_t>(option_rules[i].option) != i) {
      return false;
    }
  }
  return option_rules.size() ==
         static_cast<std::size_t>(InputOption::layer) + 1;
}
static_assert(rules_in_order());

const OptionRule& rule_of(InputOption option) {
  return option_rules[static_cast<std::size_t>(option)];
}

Need need_of(InputOption option, InputKind kind) {
  return rule_of(option).need[static_cast<std::size_t>(kind)];
}

bool given(const ConvertCommand& c, InputOption option) {
  switch (option) {
    case InputOption::stations:
      return c.stations.has_value();
    case InputOption::crs:
      return c.crs.has_value();
    case InputOption::cold_start:
      return c.cold_start.has_value();
    case InputOption::station_file:
      return c.station_file.has_value();
    case InputOption::kind:
      return c.kind.has_value();
    case InputOption::variable:
      return c.variable.has_value();
    case InputOption::layer:
      return c.layer.has_value();
  }
  std::unreachable();  // the switch is total
}

/// An option given for an input that refuses it is a usage error, never
/// ignored.
std::expected<void, UsageError> refuse_unwanted(const ConvertCommand& c,
                                                InputKind kind) {
  for (const OptionRule& rule : option_rules) {
    if (given(c, rule.option) and need_of(rule.option, kind) == Need::refused) {
      return std::unexpected{
          convert_usage(UsageErrc::not_applicable, rule.name,
                        std::format("the input is {}", name_of(kind)))};
    }
  }
  return {};
}

/// The value of an option the input requires, or the usage error that says
/// why it is needed.
template <class T>
std::expected<T, Failure> take(const std::optional<T>& field,
                               InputOption option, InputKind kind) {
  assert(need_of(option, kind) == Need::required);
  if (not field) {
    const OptionRule& rule = rule_of(option);
    return fail(
        convert_usage(UsageErrc::missing_argument, rule.name,
                      std::format("{} needs {}", name_of(kind), rule.reason)));
  }
  return *field;
}

// ---- station selections -----------------------------------------------------

std::string joined(std::span<const std::size_t> indices) {
  std::string out;
  for (const std::size_t i : indices) {
    out += std::format("{}{}", out.empty() ? "" : ",", i);
  }
  return out;
}

/// The selection the command asks for, made for a file of `count` stations.
std::expected<core::StationSelection, Failure> selection_for(
    const std::optional<StationChoice>& choice, std::size_t count) {
  const auto* indices =
      choice ? std::get_if<StationIndices>(&*choice) : nullptr;
  if (indices == nullptr) {
    return core::StationSelection::all(count);
  }
  const std::span<const std::size_t> values = indices->values();
  auto made = core::StationSelection::make(
      std::vector<std::size_t>{values.begin(), values.end()}, count);
  if (not made) {
    return fail(convert_usage(UsageErrc::bad_value,
                              rule_of(InputOption::stations).name,
                              std::format("{} ({})", describe(made.error()),
                                          describe_station_count(count)),
                              joined(values)));
  }
  return *std::move(made);
}

template <class T>
std::expected<T, Failure> lift_io(std::expected<T, io::Error>&& r) {
  if (not r) {
    return std::unexpected{Failure{std::move(r).error()}};
  }
  return *std::move(r);
}

// ---- the readers ------------------------------------------------------------
//
// Each starts from the options its kind takes, the required ones as plain
// values (take), so no reader works with a default it was never given.

Loaded load_station_file(const ConvertCommand& c, const io::ReadContext& ctx) {
  io::StationNcSelection which = io::AllStations{};
  if (c.stations and std::holds_alternative<StationIndices>(*c.stations)) {
    // The station count, to check the indices against.
    auto catalog = lift_io(io::inspect_station_netcdf(c.input, ctx));
    if (not catalog) {
      return std::unexpected{std::move(catalog).error()};
    }
    auto selection = selection_for(c.stations, catalog->value.stations.size());
    if (not selection) {
      return std::unexpected{std::move(selection).error()};
    }
    which = *std::move(selection);
  }
  return lift_io(io::read_station_netcdf(c.input, which, ctx))
      .transform([](io::Read<io::StationFile> file) {
        return Table{.value = std::move(file.value.table),
                     .warnings = std::move(file.warnings)};
      });
}

Loaded load_adcirc_netcdf(const ConvertCommand& c, const io::ReadContext& ctx) {
  constexpr InputKind kind = InputKind::adcirc_netcdf;
  const auto crs = take(c.crs, InputOption::crs, kind);
  if (not crs) {
    return std::unexpected{crs.error()};
  }
  // The inspection's warnings come again from the read.
  auto catalog = lift_io(io::inspect_adcirc_netcdf(c.input, *crs, ctx));
  if (not catalog) {
    return std::unexpected{std::move(catalog).error()};
  }
  auto selection = selection_for(c.stations, catalog->value.stations.size());
  if (not selection) {
    return std::unexpected{std::move(selection).error()};
  }
  return lift_io(io::read_adcirc_netcdf(
      c.input,
      io::AdcircNcRequest{.kind = c.kind ? *c.kind : catalog->value.kind,
                          .cold_start = c.cold_start,
                          .crs = *crs,
                          .stations = *std::move(selection)},
      ctx));
}

/// What an ADCIRC ASCII read needs, all of it given.
struct AdcircAsciiInputs {
  core::Epsg crs;
  core::Time cold_start;
  std::filesystem::path station_file;
  io::AdcircKind kind;
};

std::expected<AdcircAsciiInputs, Failure> adcirc_ascii_inputs(
    const ConvertCommand& c) {
  constexpr InputKind kind = InputKind::adcirc_ascii;
  auto crs = take(c.crs, InputOption::crs, kind);
  auto cold_start = take(c.cold_start, InputOption::cold_start, kind);
  auto station_file = take(c.station_file, InputOption::station_file, kind);
  auto output_kind = take(c.kind, InputOption::kind, kind);
  // In the order of the table: the first missing option is the error.
  if (not crs) {
    return std::unexpected{crs.error()};
  }
  if (not cold_start) {
    return std::unexpected{cold_start.error()};
  }
  if (not station_file) {
    return std::unexpected{station_file.error()};
  }
  if (not output_kind) {
    return std::unexpected{output_kind.error()};
  }
  return AdcircAsciiInputs{.crs = *crs,
                           .cold_start = *cold_start,
                           .station_file = *std::move(station_file),
                           .kind = *output_kind};
}

Loaded load_adcirc_ascii(const ConvertCommand& c,
                         const io::AdcircAsciiHeader& header,
                         const io::ReadContext& ctx) {
  auto inputs = adcirc_ascii_inputs(c);
  if (not inputs) {
    return std::unexpected{std::move(inputs).error()};
  }
  if (io::column_count(inputs->kind) != header.columns) {
    return fail(convert_usage(
        UsageErrc::bad_value, rule_of(InputOption::kind).name,
        std::format(
            "the file has {} value column{} per station: {}", header.columns,
            header.columns == 1 ? "" : "s",
            header.columns == 1 ? "elevation or pressure" : "velocity or wind"),
        std::string{kind_token(inputs->kind)}));
  }
  auto selection = selection_for(c.stations, header.stations);
  if (not selection) {
    return std::unexpected{std::move(selection).error()};
  }
  return lift_io(io::read_adcirc_ascii(
      c.input, inputs->station_file, inputs->crs,
      io::AdcircAsciiRequest{.kind = inputs->kind,
                             .cold_start = inputs->cold_start,
                             .stations = *std::move(selection)},
      ctx));
}

std::string_view name_of(const io::DflowSource& source) {
  return std::visit(
      core::Overloaded{[](const io::nc::NcName& n) { return n.view(); },
                       [](io::DflowDerived d) { return io::to_token(d); }},
      source);
}

const io::DflowSource& source_of(const io::DflowVariable& variable) {
  return std::visit(
      [](const auto& v) -> const io::DflowSource& { return v.source; },
      variable);
}

std::string variable_names(const io::DflowCatalog& catalog) {
  std::string out;
  for (const io::DflowVariable& v : catalog.variables) {
    out += std::format("{}{}", out.empty() ? "" : ", ", name_of(source_of(v)));
  }
  return out;
}

/// The choice `--variable` and `--layer` make among the file's variables.
std::expected<io::DflowChoice, Failure> dflow_choice(
    std::string_view name, std::optional<std::size_t> layer,
    const io::DflowCatalog& catalog) {
  const std::string_view layer_name = rule_of(InputOption::layer).name;
  const auto it =
      std::ranges::find_if(catalog.variables, [&](const io::DflowVariable& v) {
        return name_of(source_of(v)) == name;
      });
  if (it == catalog.variables.end()) {
    return fail(
        convert_usage(UsageErrc::bad_value, rule_of(InputOption::variable).name,
                      std::format("the file has: {}", variable_names(catalog)),
                      std::string{name}));
  }
  if (const auto* flat = std::get_if<io::Flat>(&*it)) {
    if (layer) {
      return fail(
          convert_usage(UsageErrc::not_applicable, layer_name,
                        std::format("'{}' has no layers", printable(name))));
    }
    return io::DflowChoice{io::FlatChoice{.source = flat->source}};
  }
  const auto& layered = std::get<io::Layered>(*it);
  if (not layer) {
    return fail(convert_usage(
        UsageErrc::missing_argument, layer_name,
        std::format("'{}' has {} layers", printable(name), layered.layers)));
  }
  auto at = io::AtLayer::make(layered, *layer);
  if (not at) {
    return fail(convert_usage(
        UsageErrc::bad_value, layer_name,
        std::format("'{}' has layers 1 to {}", printable(name), layered.layers),
        std::format("{}", *layer)));
  }
  return io::DflowChoice{*std::move(at)};
}

Loaded load_dflow(const ConvertCommand& c, const io::ReadContext& ctx) {
  constexpr InputKind kind = InputKind::dflow;
  const auto crs = take(c.crs, InputOption::crs, kind);
  if (not crs) {
    return std::unexpected{crs.error()};
  }
  const auto variable = take(c.variable, InputOption::variable, kind);
  if (not variable) {
    return std::unexpected{variable.error()};
  }
  auto catalog = lift_io(io::inspect_dflow(c.input, *crs, ctx));
  if (not catalog) {
    return std::unexpected{std::move(catalog).error()};
  }
  auto choice = dflow_choice(*variable, c.layer, catalog->value);
  if (not choice) {
    return std::unexpected{std::move(choice).error()};
  }
  auto selection = selection_for(c.stations, catalog->value.stations.size());
  if (not selection) {
    return std::unexpected{std::move(selection).error()};
  }
  return lift_io(
      io::read_dflow(c.input,
                     io::DflowRequest{.choice = *std::move(choice),
                                      .stations = *std::move(selection),
                                      .crs = *crs},
                     ctx));
}

Loaded load_imeds(const ConvertCommand& c, const io::ReadContext& ctx) {
  return lift_io(io::read_imeds(c.input, ctx))
      .transform([](io::Read<io::ImedsFile> file) {
        return Table{.value = std::move(file.value.table),
                     .warnings = std::move(file.warnings)};
      });
}

/// The options of `c` checked against `kind`, then `read()`.
template <class Read>
Loaded checked_load(const ConvertCommand& c, InputKind kind, Read read) {
  if (auto ok = refuse_unwanted(c, kind); not ok) {
    return fail(std::move(ok).error());
  }
  return read();
}

Loaded not_convertible(std::string subject) {
  return std::unexpected{
      Failure{io::Error{io::FormatError{.code = io::FormatErrc::not_this_format,
                                        .subject = std::move(subject)}}}};
}

Loaded load_type(const ConvertCommand& c, io::FileType type,
                 const io::ReadContext& ctx) {
  switch (type) {
    case io::FileType::station_netcdf:
    case io::FileType::foreign_cf_netcdf:
    case io::FileType::legacy_station_netcdf:
      return checked_load(c, InputKind::station_netcdf,
                          [&] { return load_station_file(c, ctx); });
    case io::FileType::adcirc_netcdf:
      return checked_load(c, InputKind::adcirc_netcdf,
                          [&] { return load_adcirc_netcdf(c, ctx); });
    case io::FileType::dflow_netcdf:
      return checked_load(c, InputKind::dflow,
                          [&] { return load_dflow(c, ctx); });
    case io::FileType::imeds:
      return checked_load(c, InputKind::imeds,
                          [&] { return load_imeds(c, ctx); });
    case io::FileType::hwm_csv:
      return fail(convert_usage(UsageErrc::not_applicable, "convert",
                                std::format("the input is a high-water-mark "
                                            "file; use '{} hwm-stats'",
                                            program_name)));
    case io::FileType::adcirc_ascii:  // detect_file says AdcircAsciiDetected
    case io::FileType::other_format_netcdf:  // and OtherFormatDetected
    case io::FileType::unrecognized_text:
    case io::FileType::unsupported_netcdf:
      return not_convertible(
          std::format("no reader recognizes it ({})", io::to_token(type)));
  }
  std::unreachable();  // the switch is total
}

Loaded load(const ConvertCommand& c, const io::FileDetection& detection,
            const io::ReadContext& ctx) {
  return std::visit(
      core::Overloaded{
          [&](io::FileType type) { return load_type(c, type, ctx); },
          [&](const io::AdcircAsciiDetected& ascii) {
            return checked_load(c, InputKind::adcirc_ascii, [&] {
              return load_adcirc_ascii(c, ascii.header, ctx);
            });
          },
          [](const io::OtherFormatDetected& other) {
            return not_convertible(
                std::format("a MetOceanViewer '{}' file, not a station series",
                            printable(other.name)));
          }},
      detection);
}

// ---- the output -------------------------------------------------------------

/// An existing target must be a regular file: the atomic write would
/// replace a symbolic link, and cannot write into a FIFO, a device or a
/// directory.
std::expected<void, UsageError> check_target(const Output& output) {
  const auto* file = std::get_if<FileOutput>(&output);
  if (file == nullptr) {
    return {};
  }
  std::error_code ec;
  const auto status = std::filesystem::symlink_status(file->path, ec);
  if (ec or status.type() == std::filesystem::file_type::not_found or
      status.type() == std::filesystem::file_type::regular) {
    return {};  // a target that cannot be inspected fails at the write
  }
  return std::unexpected{
      convert_usage(UsageErrc::bad_value, "--output",
                    "not a regular file; use -o - for standard output",
                    printable_path(file->path))};
}

/// The table as text in `format`, with the writer's warnings.
std::expected<io::Read<std::string>, io::Error> format_text(
    const core::StationTable& table, TextFormat format) {
  switch (format) {
    case TextFormat::imeds:
      return io::format_imeds(table).transform_error(io::lift<io::Error>);
    case TextFormat::csv:
      return io::pure(io::format_csv(table));
    case TextFormat::json:
      return io::format_series_json(table)
          .transform([](std::string text) { return io::pure(std::move(text)); })
          .transform_error(io::lift<io::Error>);
  }
  std::unreachable();  // the switch is total
}

/// Writes `text` atomically; the commit is abandoned when the run was
/// interrupted while the text was written.
std::expected<std::vector<io::Warning>, io::Error> write_text(
    const std::filesystem::path& path, io::Read<std::string> text,
    const core::StopToken& interrupted) {
  return io::write_file_atomic(
             path,
             [&](std::ostream& out) -> std::expected<void, io::Error> {
               out << text.value;
               if (interrupted.stop_requested()) {
                 return std::unexpected{io::Cancelled{}};
               }
               return {};
             })
      .transform([&] { return std::move(text.warnings); });
}

/// Writes the table to a file and reports the writer's warnings. Nothing is
/// written once the run is interrupted: a text file's commit checks the flag
/// after the body (the target stays as it was), a station netCDF write
/// checks it before it starts and then runs to its end.
CommandResult write_file(const FileOutput& output,
                         const core::StationTable& table,
                         const Context& context) {
  const core::StopToken& interrupted = context.services.interrupted;
  if (interrupted.stop_requested()) {
    return CommandResult{.outcome = RunOutcome::interrupted};
  }
  std::expected<std::vector<io::Warning>, io::Error> written;
  if (const std::optional<TextFormat> format = text_format(output.format)) {
    auto text = format_text(table, *format);
    if (not text) {
      context.reporter.report(describe(text.error(), output.path));
      return CommandResult{.outcome = RunOutcome::failed};
    }
    written = write_text(output.path, *std::move(text), interrupted);
  } else {
    written = io::write_station_netcdf(output.path, table,
                                       io::StationNcWriteOptions{},
                                       context.services.now());
  }
  if (not written) {
    context.reporter.report(describe(written.error(), output.path));
    return CommandResult{.outcome = RunOutcome::failed};
  }
  for (const io::Warning& warning : *written) {
    context.reporter.report(describe(warning, output.path));
  }
  return CommandResult{.outcome = RunOutcome::ok, .committed = true};
}

CommandResult write_stdout(const StdoutOutput& output,
                           const core::StationTable& table,
                           const Context& context) {
  auto text = format_text(table, output.format);
  if (not text) {
    context.reporter.report(describe(text.error(), "-"));
    return CommandResult{.outcome = RunOutcome::failed};
  }
  for (const io::Warning& warning : text->warnings) {
    context.reporter.report(describe(warning, "-"));
  }
  return CommandResult{.outcome = RunOutcome::ok,
                       .standard_output = std::move(text->value)};
}

/// How a failure before the output ends the run.
RunOutcome report_failure(const Failure& failure,
                          const std::filesystem::path& input,
                          const Context& context) {
  return std::visit(
      core::Overloaded{[&](const UsageError& e) {
                         context.reporter.report(describe(e));
                         return RunOutcome::usage;
                       },
                       [&](const io::Error& e) {
                         context.reporter.report(describe(e, input));
                         return RunOutcome::failed;
                       }},
      failure);
}

}  // namespace

CommandResult execute(const ConvertCommand& command, const Context& context) {
  if (auto target = check_target(command.output); not target) {
    context.reporter.report(describe(target.error()));
    return CommandResult{.outcome = RunOutcome::usage};
  }
  const io::ReadContext read_context{.limits = {},
                                     .stop = context.services.interrupted};
  const auto detection = io::detect_file(command.input, read_context.limits);
  if (not detection) {
    context.reporter.report(describe(detection.error(), command.input));
    return CommandResult{.outcome = RunOutcome::failed};
  }
  const Loaded loaded = load(command, *detection, read_context);
  if (not loaded) {
    return CommandResult{
        .outcome = report_failure(loaded.error(), command.input, context)};
  }
  for (const io::Warning& warning : loaded->warnings) {
    context.reporter.report(describe(warning, command.input));
  }
  if (loaded->value.total_samples() == 0) {
    context.reporter.report(
        Diagnostic{.severity = Severity::warning,
                   .code = "no_data",
                   .message = std::format("{}: no samples: nothing written",
                                          printable_path(command.input))});
    return CommandResult{.outcome = RunOutcome::no_data};
  }
  return std::visit(
      core::Overloaded{[&](const FileOutput& file) {
                         return write_file(file, loaded->value, context);
                       },
                       [&](const StdoutOutput& out) {
                         return write_stdout(out, loaded->value, context);
                       }},
      command.output);
}

}  // namespace mov::cli
