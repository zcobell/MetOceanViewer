// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// `metocean-data convert`: detect the input, read it with its io reader,
// write the table in the format asked for (docs/cli.md).

#include <algorithm>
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
#include <utility>
#include <variant>
#include <vector>

#include "execution.hpp"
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
                         std::string expected) {
  return UsageError{.code = code,
                    .subject = std::string{subject},
                    .expected = std::move(expected),
                    .topic = HelpTopic::convert};
}

// ---- which options each kind of input takes ---------------------------------

enum class Need : std::uint8_t { refused, optional, required };

struct InputRules {
  std::string_view kind_name;
  Need crs;
  Need stations;
  Need cold_start;
  Need station_file;
  Need kind;
  Need variable;
  Need layer;
};

constexpr InputRules station_file_rules{.kind_name = "station netCDF",
                                        .crs = Need::refused,
                                        .stations = Need::optional,
                                        .cold_start = Need::refused,
                                        .station_file = Need::refused,
                                        .kind = Need::refused,
                                        .variable = Need::refused,
                                        .layer = Need::refused};
constexpr InputRules adcirc_netcdf_rules{.kind_name = "ADCIRC netCDF output",
                                         .crs = Need::required,
                                         .stations = Need::optional,
                                         .cold_start = Need::optional,
                                         .station_file = Need::refused,
                                         .kind = Need::optional,
                                         .variable = Need::refused,
                                         .layer = Need::refused};
constexpr InputRules adcirc_ascii_rules{.kind_name = "ADCIRC ASCII output",
                                        .crs = Need::required,
                                        .stations = Need::optional,
                                        .cold_start = Need::required,
                                        .station_file = Need::required,
                                        .kind = Need::required,
                                        .variable = Need::refused,
                                        .layer = Need::refused};
constexpr InputRules dflow_rules{.kind_name = "a D-Flow FM history file",
                                 .crs = Need::required,
                                 .stations = Need::optional,
                                 .cold_start = Need::refused,
                                 .station_file = Need::refused,
                                 .kind = Need::refused,
                                 .variable = Need::required,
                                 .layer = Need::optional};
constexpr InputRules imeds_rules{.kind_name = "IMEDS",
                                 .crs = Need::refused,
                                 .stations = Need::refused,
                                 .cold_start = Need::refused,
                                 .station_file = Need::refused,
                                 .kind = Need::refused,
                                 .variable = Need::refused,
                                 .layer = Need::refused};

/// One option checked against what the input needs.
struct OptionCheck {
  std::string_view option;
  bool given;
  Need need;
  /// Why a required option is required.
  std::string_view reason;
};

std::expected<void, UsageError> check_options(const ConvertCommand& c,
                                              const InputRules& rules) {
  const std::array checks{
      OptionCheck{.option = "--crs",
                  .given = c.crs.has_value(),
                  .need = rules.crs,
                  .reason = "the CRS of the station coordinates, which the "
                            "file does not say (EPSG:4326 for longitude and "
                            "latitude)"},
      OptionCheck{.option = "--stations",
                  .given = c.stations.has_value(),
                  .need = rules.stations,
                  .reason = ""},
      OptionCheck{.option = "--cold-start",
                  .given = c.cold_start.has_value(),
                  .need = rules.cold_start,
                  .reason = "the start of the model run: the output's times "
                            "count seconds from it"},
      OptionCheck{.option = "--station-file",
                  .given = c.station_file.has_value(),
                  .need = rules.station_file,
                  .reason = "the station file of the run (positions and "
                            "names)"},
      OptionCheck{.option = "--kind",
                  .given = c.kind.has_value(),
                  .need = rules.kind,
                  .reason = "which output the file is: elevation, velocity, "
                            "pressure or wind"},
      OptionCheck{.option = "--variable",
                  .given = c.variable.has_value(),
                  .need = rules.variable,
                  .reason = "which of the file's variables to convert"},
      OptionCheck{.option = "--layer",
                  .given = c.layer.has_value(),
                  .need = rules.layer,
                  .reason = ""},
  };
  for (const OptionCheck& check : checks) {
    if (check.given and check.need == Need::refused) {
      return std::unexpected{
          convert_usage(UsageErrc::not_applicable, check.option,
                        std::format("the input is {}", rules.kind_name))};
    }
    if (not check.given and check.need == Need::required) {
      return std::unexpected{convert_usage(
          UsageErrc::missing_argument, check.option,
          std::format("{} needs {}", rules.kind_name, check.reason))};
    }
  }
  return {};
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
    UsageError error = convert_usage(
        UsageErrc::bad_value, "--stations",
        std::format("{} (the file has {} stations, 0 to {})",
                    describe(made.error()), count, count == 0 ? 0 : count - 1));
    error.value = joined(values);
    return std::unexpected{Failure{std::move(error)}};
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
  const core::Epsg crs = c.crs.value_or(core::Epsg::wgs84());
  // The inspection's warnings come again from the read.
  auto catalog = lift_io(io::inspect_adcirc_netcdf(c.input, crs, ctx));
  if (not catalog) {
    return std::unexpected{std::move(catalog).error()};
  }
  auto selection = selection_for(c.stations, catalog->value.stations.size());
  if (not selection) {
    return std::unexpected{std::move(selection).error()};
  }
  return lift_io(io::read_adcirc_netcdf(
      c.input,
      io::AdcircNcRequest{.kind = c.kind.value_or(catalog->value.kind),
                          .cold_start = c.cold_start,
                          .crs = crs,
                          .stations = *std::move(selection)},
      ctx));
}

Loaded load_adcirc_ascii(const ConvertCommand& c,
                         const io::AdcircAsciiHeader& header,
                         const io::ReadContext& ctx) {
  const io::AdcircKind kind = c.kind.value_or(io::AdcircKind::elevation);
  if (io::column_count(kind) != header.columns) {
    UsageError error = convert_usage(
        UsageErrc::bad_value, "--kind",
        std::format("the file has {} value column{} per station: {}",
                    header.columns, header.columns == 1 ? "" : "s",
                    header.columns == 1 ? "elevation or pressure"
                                        : "velocity or wind"));
    error.value = std::string{kind_token(kind)};
    return std::unexpected{Failure{std::move(error)}};
  }
  auto selection = selection_for(c.stations, header.stations);
  if (not selection) {
    return std::unexpected{std::move(selection).error()};
  }
  return lift_io(io::read_adcirc_ascii(
      c.input, c.station_file.value_or(std::filesystem::path{}),
      c.crs.value_or(core::Epsg::wgs84()),
      io::AdcircAsciiRequest{.kind = kind,
                             .cold_start = c.cold_start.value_or(core::Time{}),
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
    const ConvertCommand& c, const io::DflowCatalog& catalog) {
  const std::string& name = c.variable.value_or(std::string{});
  const auto it =
      std::ranges::find_if(catalog.variables, [&](const io::DflowVariable& v) {
        return name_of(source_of(v)) == name;
      });
  if (it == catalog.variables.end()) {
    UsageError error =
        convert_usage(UsageErrc::bad_value, "--variable",
                      std::format("the file has: {}", variable_names(catalog)));
    error.value = name;
    return std::unexpected{Failure{std::move(error)}};
  }
  if (const auto* flat = std::get_if<io::Flat>(&*it)) {
    if (c.layer) {
      return std::unexpected{Failure{
          convert_usage(UsageErrc::not_applicable, "--layer",
                        std::format("'{}' has no layers", printable(name)))}};
    }
    return io::DflowChoice{io::FlatChoice{.source = flat->source}};
  }
  const auto& layered = std::get<io::Layered>(*it);
  if (not c.layer) {
    return std::unexpected{Failure{convert_usage(
        UsageErrc::missing_argument, "--layer",
        std::format("'{}' has {} layers", printable(name), layered.layers))}};
  }
  auto at = io::AtLayer::make(layered, *c.layer);
  if (not at) {
    UsageError error =
        convert_usage(UsageErrc::bad_value, "--layer",
                      std::format("'{}' has layers 1 to {}", printable(name),
                                  layered.layers));
    error.value = std::format("{}", *c.layer);
    return std::unexpected{Failure{std::move(error)}};
  }
  return io::DflowChoice{*std::move(at)};
}

Loaded load_dflow(const ConvertCommand& c, const io::ReadContext& ctx) {
  const core::Epsg crs = c.crs.value_or(core::Epsg::wgs84());
  auto catalog = lift_io(io::inspect_dflow(c.input, crs, ctx));
  if (not catalog) {
    return std::unexpected{std::move(catalog).error()};
  }
  auto choice = dflow_choice(c, catalog->value);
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
                                      .crs = crs},
                     ctx));
}

Loaded load_imeds(const ConvertCommand& c, const io::ReadContext& ctx) {
  return lift_io(io::read_imeds(c.input, ctx))
      .transform([](io::Read<io::ImedsFile> file) {
        return Table{.value = std::move(file.value.table),
                     .warnings = std::move(file.warnings)};
      });
}

Loaded not_convertible(std::string subject) {
  return std::unexpected{
      Failure{io::Error{io::FormatError{.code = io::FormatErrc::not_this_format,
                                        .subject = std::move(subject)}}}};
}

/// The rules and the reader of an input whose kind needs nothing more than
/// its FileType.
Loaded load_type(const ConvertCommand& c, io::FileType type,
                 const io::ReadContext& ctx) {
  const auto checked = [&](const InputRules& rules, auto read) -> Loaded {
    const auto ok = check_options(c, rules);
    if (not ok) {
      return std::unexpected{Failure{ok.error()}};
    }
    return read(c, ctx);
  };
  switch (type) {
    case io::FileType::station_netcdf:
    case io::FileType::foreign_cf_netcdf:
    case io::FileType::legacy_station_netcdf:
      return checked(station_file_rules, load_station_file);
    case io::FileType::adcirc_netcdf:
      return checked(adcirc_netcdf_rules, load_adcirc_netcdf);
    case io::FileType::dflow_netcdf:
      return checked(dflow_rules, load_dflow);
    case io::FileType::imeds:
      return checked(imeds_rules, load_imeds);
    case io::FileType::hwm_csv:
      return std::unexpected{Failure{convert_usage(
          UsageErrc::not_applicable, "convert",
          "the input is a high-water-mark file; use 'metocean-data "
          "hwm-stats'")}};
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
          [&](const io::AdcircAsciiDetected& ascii) -> Loaded {
            const auto ok = check_options(c, adcirc_ascii_rules);
            if (not ok) {
              return std::unexpected{Failure{ok.error()}};
            }
            return load_adcirc_ascii(c, ascii.header, ctx);
          },
          [](const io::OtherFormatDetected& other) {
            return not_convertible(
                std::format("a MetOceanViewer '{}' file, not a station series",
                            printable(other.name)));
          }},
      detection);
}

// ---- the output -------------------------------------------------------------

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

TextFormat text_format_of(OutputFormat format) {
  switch (format) {
    case OutputFormat::imeds:
      return TextFormat::imeds;
    case OutputFormat::csv:
      return TextFormat::csv;
    case OutputFormat::json:
    case OutputFormat::netcdf:  // write_file never asks for it
      return TextFormat::json;
  }
  std::unreachable();  // the switch is total
}

/// Writes the table to a file; the warnings of the writer are reported.
/// Nothing is written once the run is interrupted: a text file's commit
/// checks the flag after the body (the target stays as it was), a station
/// netCDF write checks it before it starts and then runs to its end.
RunOutcome write_file(const FileOutput& output, const core::StationTable& table,
                      const Context& context) {
  const core::StopToken& interrupted = context.services.interrupted;
  if (interrupted.stop_requested()) {
    return RunOutcome::interrupted;
  }
  std::expected<std::vector<io::Warning>, io::Error> written;
  if (output.format == OutputFormat::netcdf) {
    written = io::write_station_netcdf(output.path, table,
                                       io::StationNcWriteOptions{},
                                       context.services.now());
  } else {
    auto text = format_text(table, text_format_of(output.format));
    if (not text) {
      context.reporter.report(describe(text.error(), output.path));
      return RunOutcome::failed;
    }
    written = io::write_file_atomic(
                  output.path,
                  [&](std::ostream& out) -> std::expected<void, io::Error> {
                    out << text->value;
                    if (interrupted.stop_requested()) {
                      return std::unexpected{io::Cancelled{}};
                    }
                    return {};
                  })
                  .transform([&] { return std::move(text->warnings); });
  }
  if (not written) {
    context.reporter.report(describe(written.error(), output.path));
    return RunOutcome::failed;
  }
  for (const io::Warning& warning : *written) {
    context.reporter.report(describe(warning, output.path));
  }
  return RunOutcome::ok;
}

Execution write_stdout(const StdoutOutput& output,
                       const core::StationTable& table,
                       const Context& context) {
  auto text = format_text(table, output.format);
  if (not text) {
    context.reporter.report(describe(text.error(), "-"));
    return Execution{.outcome = RunOutcome::failed};
  }
  for (const io::Warning& warning : text->warnings) {
    context.reporter.report(describe(warning, "-"));
  }
  return Execution{.outcome = RunOutcome::ok,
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

Execution execute(const ConvertCommand& command, const Context& context) {
  const io::ReadContext read_context{.limits = {},
                                     .stop = context.services.interrupted};
  const auto detection = io::detect_file(command.input, read_context.limits);
  if (not detection) {
    context.reporter.report(describe(detection.error(), command.input));
    return Execution{.outcome = RunOutcome::failed};
  }
  const Loaded loaded = load(command, *detection, read_context);
  if (not loaded) {
    return Execution{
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
    return Execution{.outcome = RunOutcome::no_data};
  }
  return std::visit(
      core::Overloaded{[&](const FileOutput& file) {
                         return Execution{.outcome = write_file(
                                              file, loaded->value, context)};
                       },
                       [&](const StdoutOutput& out) {
                         return write_stdout(out, loaded->value, context);
                       }},
      command.output);
}

}  // namespace mov::cli
