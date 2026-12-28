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
#include <iterator>
#include <optional>
#include <ostream>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "commands.hpp"
#include "mov/cli/command.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/cli/series_output.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/enum_table.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station_table.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/csv_export.hpp"
#include "mov/io/daily_at_station.hpp"
#include "mov/io/dflow.hpp"
#include "mov/io/error.hpp"
#include "mov/io/export_format.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/file_written.hpp"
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
/// What an input holds: a table of instants, or daily values (decision 34,
/// a daily station netCDF file).
using Series =
    std::variant<core::StationTable, std::vector<io::DailyAtStation>>;
using Loaded = std::expected<io::Read<Series>, Failure>;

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
  station_axes,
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
    OptionRule{
        InputOption::station_axes, "--station-axes", "", {no, may, no, no, no}},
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
               "which output the file is: elevation, velocity, pressure, "
               "wind, ice or water-level-correction",
               {no, may, must, no, no}},
    OptionRule{InputOption::variable,
               "--variable",
               "the variable to convert (one of the file's, or a derived one)",
               {no, no, no, must, no}},
    OptionRule{InputOption::layer, "--layer", "", {no, no, no, may, no}},
};

static_assert(core::indexed_by_enumerator(option_rules, &OptionRule::option) and
              option_rules.size() ==
                  static_cast<std::size_t>(InputOption::layer) + 1);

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
    case InputOption::station_axes:
      return c.station_axes.has_value();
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
  const auto refused =
      std::ranges::find_if(option_rules, [&](const OptionRule& rule) {
        return given(c, rule.option) and
               need_of(rule.option, kind) == Need::refused;
      });
  if (refused == option_rules.end()) {
    return {};
  }
  return std::unexpected{
      convert_usage(UsageErrc::not_applicable, refused->name,
                    std::format("the input is {}", name_of(kind)))};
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
  return core::joined(indices, ",", [](std::string& out, std::size_t i) {
    std::format_to(std::back_inserter(out), "{}", i);
  });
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

/// A reader's result as what convert loaded.
template <class T>
Loaded as_loaded(std::expected<io::Read<T>, io::Error>&& r) {
  if (not r) {
    return std::unexpected{Failure{std::move(r).error()}};
  }
  return io::Read<Series>{.value = Series{std::move(r->value)},
                          .warnings = std::move(r->warnings)};
}

/// The writer format of an output, as io names it.
io::ExportFormat export_format_of(const Output& output) {
  const auto of_text = [](TextFormat f) {
    switch (f) {
      case TextFormat::imeds:
        return io::ExportFormat::imeds;
      case TextFormat::csv:
        return io::ExportFormat::csv;
      case TextFormat::json:
        return io::ExportFormat::series_json;
    }
    std::unreachable();  // the switch is total
  };
  return std::visit(
      core::Overloaded{
          [&](const FileOutput& f) {
            const auto text = text_format(f.format);
            return text ? of_text(*text) : io::ExportFormat::station_netcdf;
          },
          [&](const StdoutOutput& o) { return of_text(o.format); }},
      output);
}

bool is_daily(const io::StationFileOrigin& origin) {
  const auto* v5 = std::get_if<io::V5Origin>(&origin);
  return v5 != nullptr and v5->daily.has_value();
}

// ---- the readers ------------------------------------------------------------
//
// Each starts from the options its kind takes, the required ones as plain
// values (take), so no reader works with a default it was never given.

/// The output cannot hold daily values (IMEDS rows are instants): a usage
/// error, before any data is read.
UsageError daily_refused(const Output& output) {
  const auto* file = std::get_if<FileOutput>(&output);
  return convert_usage(
      UsageErrc::format_mismatch,
      file != nullptr ? printable_path(file->path) : std::string{"-"},
      "IMEDS rows are instants and the input holds daily values (local "
      "calendar days); write station netCDF, CSV or JSON");
}

Loaded load_station_file(const ConvertCommand& c, const io::ReadContext& ctx) {
  // Whether the file holds instants or days, and its station count. The
  // inspection's warnings come again from the read.
  auto catalog = lift_io(io::inspect_station_netcdf(c.input, ctx));
  if (not catalog) {
    return std::unexpected{std::move(catalog).error()};
  }
  const bool daily = is_daily(catalog->value.origin);
  if (daily and not io::accepts_daily(export_format_of(c.output))) {
    return fail(daily_refused(c.output));
  }
  io::StationNcSelection which = io::AllStations{};
  if (c.stations and std::holds_alternative<StationIndices>(*c.stations)) {
    auto selection = selection_for(c.stations, catalog->value.stations.size());
    if (not selection) {
      return std::unexpected{std::move(selection).error()};
    }
    which = *std::move(selection);
  }
  if (daily) {
    return as_loaded(io::read_daily_station_netcdf(c.input, which, ctx)
                         .transform([](io::Read<io::DailyStationFile> file) {
                           return io::Read<std::vector<io::DailyAtStation>>{
                               .value = std::move(file.value.stations),
                               .warnings = std::move(file.warnings)};
                         }));
  }
  return as_loaded(io::read_station_netcdf(c.input, which, ctx)
                       .transform([](io::Read<io::StationFile> file) {
                         return io::Read<core::StationTable>{
                             .value = std::move(file.value.table),
                             .warnings = std::move(file.warnings)};
                       }));
}

Loaded load_adcirc_netcdf(const ConvertCommand& c, const io::ReadContext& ctx) {
  constexpr InputKind kind = InputKind::adcirc_netcdf;
  const auto crs = take(c.crs, InputOption::crs, kind);
  if (not crs) {
    return std::unexpected{crs.error()};
  }
  // The inspection's warnings come again from the read.
  const io::AxisOrder axes = c.station_axes.value_or(io::AxisOrder::automatic);
  auto catalog = lift_io(
      io::inspect_adcirc_netcdf(c.input, {.crs = *crs, .axes = axes}, ctx));
  if (not catalog) {
    return std::unexpected{std::move(catalog).error()};
  }
  auto selection = selection_for(c.stations, catalog->value.stations.size());
  if (not selection) {
    return std::unexpected{std::move(selection).error()};
  }
  return as_loaded(io::read_adcirc_netcdf(
      c.input,
      io::AdcircNcRequest{.kind = c.kind ? *c.kind : catalog->value.kind,
                          .cold_start = c.cold_start,
                          .crs = *crs,
                          .stations = *std::move(selection),
                          .axes = axes},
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
  return as_loaded(io::read_adcirc_ascii(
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
  return core::joined(
      catalog.variables | std::views::transform([](const io::DflowVariable& v) {
        return name_of(source_of(v));
      }),
      ", ");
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
  return as_loaded(
      io::read_dflow(c.input,
                     io::DflowRequest{.choice = *std::move(choice),
                                      .stations = *std::move(selection),
                                      .crs = *crs},
                     ctx));
}

Loaded load_imeds(const ConvertCommand& c, const io::ReadContext& ctx) {
  return as_loaded(
      io::read_imeds(c.input, ctx).transform([](io::Read<io::ImedsFile> file) {
        return io::Read<core::StationTable>{
            .value = std::move(file.value.table),
            .warnings = std::move(file.warnings)};
      }));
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
    case io::FileType::session:
      return fail(convert_usage(UsageErrc::not_applicable, "convert",
                                "the input is a session, which the "
                                "MetOceanViewer application opens"));
    case io::FileType::legacy_session:
      return fail(convert_usage(
          UsageErrc::not_applicable, "convert",
          "the input is a session of MetOceanViewer 4, which that version "
          "opens; it holds no data, only the paths of its files: convert "
          "those"));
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

/// An existing target must be a regular file, or a symbolic link to one (the
/// atomic write replaces what a link names): it cannot write into a FIFO, a
/// device or a directory.
std::expected<void, UsageError> check_target(const Output& output) {
  const auto* file = std::get_if<FileOutput>(&output);
  if (file == nullptr) {
    return {};
  }
  std::error_code ec;
  const auto status = std::filesystem::status(file->path, ec);
  if (ec or status.type() == std::filesystem::file_type::not_found or
      status.type() == std::filesystem::file_type::regular) {
    return {};  // a target that cannot be inspected fails at the write
  }
  return std::unexpected{
      convert_usage(UsageErrc::bad_value, "--output",
                    "not a regular file; use -o - for standard output",
                    printable_path(file->path))};
}

/// What a writer tells about the file, or why it did not write.
using Written = std::expected<io::FileWritten, io::Error>;

/// The IMEDS writer has no daily form; load_station_file refuses the
/// combination first, so this is the io-level refusal behind it.
io::Error no_daily_imeds() {
  return io::FormatError{.code = io::FormatErrc::unsupported_cadence,
                         .subject = "IMEDS"};
}

/// A table as text in `format`, whole, for standard output.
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

/// Daily values as text in `format`, whole, for standard output.
std::expected<io::Read<std::string>, io::Error> format_text(
    std::span<const io::DailyAtStation> stations, TextFormat format) {
  switch (format) {
    case TextFormat::imeds:
      return std::unexpected{no_daily_imeds()};
    case TextFormat::csv:
      return io::pure(io::format_csv(stations));
    case TextFormat::json:
      return io::format_series_json(stations)
          .transform([](std::string text) { return io::pure(std::move(text)); })
          .transform_error(io::lift<io::Error>);
  }
  std::unreachable();  // the switch is total
}

/// A table streamed into its file by the io writer; `stop` is checked
/// between the writer's chunks and before the rename.
Written write_series(const FileOutput& output, const core::StationTable& table,
                     const Context& context) {
  const core::StopToken& stop = context.services.interrupted;
  switch (output.format) {
    case OutputFormat::netcdf:
      return io::write_station_netcdf(output.path, table, {},
                                      context.services.now(), stop);
    case OutputFormat::imeds:
      return io::write_imeds(output.path, table, "MetOceanViewer", stop);
    case OutputFormat::csv:
      return io::file_written(io::write_csv(output.path, table, stop));
    case OutputFormat::json:
      return io::file_written(
          io::write_series_json(output.path, table, {}, stop));
  }
  std::unreachable();  // the switch is total
}

/// Daily values streamed into their file, as above.
Written write_series(const FileOutput& output,
                     std::span<const io::DailyAtStation> stations,
                     const Context& context) {
  const core::StopToken& stop = context.services.interrupted;
  switch (output.format) {
    case OutputFormat::netcdf:
      return io::write_station_netcdf(output.path, stations, {},
                                      context.services.now(), stop);
    case OutputFormat::imeds:
      return std::unexpected{no_daily_imeds()};
    case OutputFormat::csv:
      return io::file_written(io::write_csv(output.path, stations, stop));
    case OutputFormat::json:
      return io::file_written(
          io::write_series_json(output.path, stations, stop));
  }
  std::unreachable();  // the switch is total
}

/// Writes the data to a file and reports the writer's warnings. A stop
/// (the interrupt) before the rename leaves the target as it was: the run
/// ends interrupted. Once the file is in place it is `committed`, whatever
/// the flag says later, even when syncing its directory then failed.
CommandResult write_file(const FileOutput& output, const Series& series,
                         const Context& context) {
  const Written written = std::visit(
      [&](const auto& data) { return write_series(output, data, context); },
      series);
  if (not written) {
    if (std::holds_alternative<io::Cancelled>(written.error())) {
      return CommandResult{.outcome = RunOutcome::interrupted};
    }
    context.reporter.report(describe(written.error(), output.path));
    return CommandResult{.outcome = RunOutcome::failed};
  }
  for (const io::Warning& warning : written->warnings) {
    context.reporter.report(describe(warning, output.path));
  }
  if (written->not_durable) {
    // The file is in place, and may not survive a crash.
    context.reporter.report(
        describe(io::Error{*written->not_durable}, output.path));
    return CommandResult{.outcome = RunOutcome::failed, .committed = true};
  }
  return CommandResult{.outcome = RunOutcome::ok, .committed = true};
}

/// The data as text, held whole until run() writes it (standard output is
/// written only when the run succeeds).
CommandResult write_stdout(const StdoutOutput& output, const Series& series,
                           const Context& context) {
  auto text = std::visit(
      [&](const auto& data) { return format_text(data, output.format); },
      series);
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

std::size_t samples_in(const Series& series) {
  return std::visit(
      core::Overloaded{
          [](const core::StationTable& t) { return t.total_samples(); },
          [](const std::vector<io::DailyAtStation>& d) {
            return daily_samples(d);
          }},
      series);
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
                         // An interrupted read says nothing more: run()
                         // reports the outcome.
                         if (std::holds_alternative<io::Cancelled>(e)) {
                           return RunOutcome::interrupted;
                         }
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
  if (samples_in(loaded->value) == 0) {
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
