// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// to_command: the command line as a typed Command, or the precise usage
// error (docs/providers-design.md section 9, docs/cli.md).

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstddef>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/cli/command.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/station_netcdf.hpp"

namespace {

using mov::cli::Command;
using mov::cli::ConvertCommand;
using mov::cli::DiagnosticsFormat;
using mov::cli::FileOutput;
using mov::cli::HelpTopic;
using mov::cli::HwmStatsCommand;
using mov::cli::OutputFormat;
using mov::cli::ShowHelp;
using mov::cli::ShowVersion;
using mov::cli::StationIndices;
using mov::cli::StdoutOutput;
using mov::cli::TextFormat;
using mov::cli::UsageErrc;
using mov::cli::UsageError;
using mov::cli::Verbosity;

std::expected<Command, UsageError> parse(
    std::initializer_list<std::string_view> args) {
  const std::vector<std::string_view> v{args};
  return mov::cli::to_command(v);
}

ConvertCommand convert_of(std::initializer_list<std::string_view> args) {
  const auto command = parse(args);
  REQUIRE(command.has_value());
  const auto* convert = std::get_if<ConvertCommand>(&command->action);
  REQUIRE(convert != nullptr);
  return *convert;
}

HwmStatsCommand hwm_of(std::initializer_list<std::string_view> args) {
  const auto command = parse(args);
  REQUIRE(command.has_value());
  const auto* hwm = std::get_if<HwmStatsCommand>(&command->action);
  REQUIRE(hwm != nullptr);
  return *hwm;
}

UsageError usage_of(std::initializer_list<std::string_view> args) {
  const auto command = parse(args);
  REQUIRE(not command.has_value());
  return command.error();
}

mov::core::Time utc(std::string_view text) {
  return mov::core::parse_utc_datetime(text).value();
}

// A constructor, not an aggregate: the table below stays one row per line.
struct ErrorRow {
  ErrorRow(std::vector<std::string_view> a, UsageErrc c, std::string s,
           HelpTopic t)
      : args{std::move(a)}, code{c}, subject{std::move(s)}, topic{t} {}
  std::vector<std::string_view> args;
  UsageErrc code;
  std::string subject;
  HelpTopic topic;
};

}  // namespace

TEST_CASE("to_command: help and version", "[cli][to_command]") {
  CHECK(parse({"--help"}) ==
        Command{.action = ShowHelp{.topic = HelpTopic::general}});
  CHECK(parse({"-h"}) ==
        Command{.action = ShowHelp{.topic = HelpTopic::general}});
  CHECK(parse({"--version"}) == Command{.action = ShowVersion{}});
  CHECK(parse({"convert", "--help"}) ==
        Command{.action = ShowHelp{.topic = HelpTopic::convert}});
  // --help wins over everything else on the line, even what does not parse.
  CHECK(parse({"hwm-stats", "--bogus", "-h"}) ==
        Command{.action = ShowHelp{.topic = HelpTopic::hwm_stats}});
  // ... but not after "--", where it is a file name.
  CHECK(usage_of({"hwm-stats", "--units", "m", "--", "--help", "x"}).code ==
        UsageErrc::extra_argument);
}

TEST_CASE("to_command: convert, the smallest command line",
          "[cli][to_command]") {
  const ConvertCommand c = convert_of({"convert", "in.imeds", "-o", "out.nc"});
  CHECK(c ==
        ConvertCommand{.input = "in.imeds",
                       .output = FileOutput{.path = "out.nc",
                                            .format = OutputFormat::netcdf}});
  CHECK(c.stations == std::nullopt);
  CHECK(c.crs == std::nullopt);
}

TEST_CASE("to_command: convert, the output format", "[cli][to_command]") {
  CHECK(convert_of({"convert", "a", "-o", "b.CSV"}).output ==
        mov::cli::Output{
            FileOutput{.path = "b.CSV", .format = OutputFormat::csv}});
  CHECK(convert_of({"convert", "a", "--output=b.imeds"}).output ==
        mov::cli::Output{
            FileOutput{.path = "b.imeds", .format = OutputFormat::imeds}});
  CHECK(
      convert_of({"convert", "a", "-o", "b.txt", "--format", "json"}).output ==
      mov::cli::Output{
          FileOutput{.path = "b.txt", .format = OutputFormat::json}});
  CHECK(convert_of({"convert", "a", "-o", "b.json", "--format=json"}).output ==
        mov::cli::Output{
            FileOutput{.path = "b.json", .format = OutputFormat::json}});
  CHECK(convert_of({"convert", "a", "-o", "-", "--format", "csv"}).output ==
        mov::cli::Output{StdoutOutput{.format = TextFormat::csv}});
  CHECK(convert_of({"convert", "-o", "-", "a", "--format", "imeds"}).output ==
        mov::cli::Output{StdoutOutput{.format = TextFormat::imeds}});
}

TEST_CASE("to_command: convert, every input option", "[cli][to_command]") {
  const ConvertCommand c = convert_of(
      {"convert",        "fort.61",      "-o",           "out.csv",
       "--stations",     "2,0,5",        "--crs",        "epsg:26915",
       "--station-axes", "exchanged",    "--cold-start", "2026-09-01T00:00:00Z",
       "--station-file", "stations.txt", "--kind",       "velocity",
       "--variable",     "waterlevel",   "--layer",      "3",
       "--diagnostics",  "json",         "--quiet"});
  const auto indices = StationIndices::make({2, 0, 5});
  CHECK(c.stations == indices.transform([](const StationIndices& i) {
    return mov::cli::StationChoice{i};
  }));
  CHECK(c.crs == mov::core::Epsg::make(26915).value());
  CHECK(c.station_axes == mov::io::AxisOrder::exchanged);
  CHECK(c.cold_start == utc("2026-09-01T00:00:00Z"));
  CHECK(c.station_file == std::filesystem::path{"stations.txt"});
  CHECK(c.kind == mov::io::AdcircKind::velocity);
  CHECK(c.variable == "waterlevel");
  CHECK(c.layer == std::size_t{3});
  const auto command =
      parse({"convert", "a", "-o", "b.nc", "--diagnostics", "json", "--quiet"});
  REQUIRE(command.has_value());
  CHECK(command->diagnostics.format == DiagnosticsFormat::json);
  CHECK(command->diagnostics.verbosity == Verbosity::quiet);
  CHECK(convert_of({"convert", "a", "-o", "b.nc", "--stations", "all"})
            .stations == mov::cli::StationChoice{mov::io::AllStations{}});
}

TEST_CASE("to_command: --station-axes", "[cli][to_command]") {
  using mov::io::AxisOrder;
  const auto axes = [](std::string_view word) {
    return convert_of({"convert", "a", "-o", "b.nc", "--station-axes", word})
        .station_axes;
  };
  CHECK(axes("automatic") == AxisOrder::automatic);
  CHECK(axes("as-written") == AxisOrder::as_written);
  CHECK(axes("exchanged") == AxisOrder::exchanged);
  CHECK(not convert_of({"convert", "a", "-o", "b.nc"}).station_axes);
}

TEST_CASE("to_command: values that start with a dash are values",
          "[cli][to_command]") {
  const HwmStatsCommand h = hwm_of({"hwm-stats", "marks.csv", "--units", "m",
                                    "--breaks", "-3,-2,-1,0,1,2,3"});
  CHECK(h.breaks.as_given()[0] == -3.0);
  // An argument that starts with a dash is an option, unless it is "-"
  // or follows "--", after which everything is an argument.
  CHECK(usage_of({"hwm-stats", "-odd.csv", "--units", "m"}).code ==
        UsageErrc::unknown_option);
  CHECK(hwm_of({"hwm-stats", "--units", "m", "--", "-odd.csv"}).input ==
        std::filesystem::path{"-odd.csv"});
  // "-" is an argument, and standard input is not an input convert or
  // hwm-stats reads.
  const UsageError dash = usage_of({"hwm-stats", "-", "--units", "m"});
  CHECK(dash.code == UsageErrc::bad_value);
  CHECK(dash.subject == "FILE");
  CHECK(dash.expected == "a file name (standard input is not supported)");
  CHECK(usage_of({"convert", "-", "-o", "x.csv"}).subject == "IN");
}

TEST_CASE("to_command: -h is help only where it is an option",
          "[cli][to_command]") {
  // The value of --variable, not a request for help.
  const ConvertCommand c =
      convert_of({"convert", "his.nc", "-o", "x.csv", "--variable", "-h"});
  CHECK(c.variable == "-h");
  CHECK(convert_of({"convert", "his.nc", "-o", "x.csv", "--variable=--help"})
            .variable == "--help");
  // After the value, it is help again.
  CHECK(parse({"convert", "--variable", "-h", "-h"}) ==
        Command{.action = ShowHelp{.topic = HelpTopic::convert}});
}

TEST_CASE("to_command: hwm-stats", "[cli][to_command]") {
  const HwmStatsCommand h = hwm_of({"hwm-stats", "marks.csv", "--units", "ft"});
  CHECK(h == HwmStatsCommand{.input = "marks.csv",
                             .unit = mov::core::LengthUnit::foot,
                             .intercept = mov::core::Intercept::through_origin,
                             .breaks = mov::cli::ClassBreaks::default_for(
                                 mov::core::LengthUnit::foot),
                             .format = mov::cli::ReportFormat::text});
  const HwmStatsCommand m = hwm_of({"hwm-stats", "marks.csv", "--units=m",
                                    "--with-intercept", "--format", "json"});
  CHECK(m.unit == mov::core::LengthUnit::meter);
  CHECK(m.intercept == mov::core::Intercept::free);
  CHECK(m.breaks.classes() == mov::core::ErrorClasses::meters_default());
  CHECK(m.format == mov::cli::ReportFormat::json);
  // Breaks are in --units.
  const HwmStatsCommand b =
      hwm_of({"hwm-stats", "x", "--breaks", "-5,-3.5,-1.5,0,1.5,3.5,5",
              "--units", "ft"});
  CHECK(b.breaks ==
        mov::cli::ClassBreaks::default_for(mov::core::LengthUnit::foot));
}

TEST_CASE("to_command: usage errors are precise", "[cli][to_command]") {
  const auto row = GENERATE(values<ErrorRow>({
      {{}, UsageErrc::missing_command, "", HelpTopic::general},
      {{"frobnicate"},
       UsageErrc::unknown_command,
       "frobnicate",
       HelpTopic::general},
      {{"--bogus"}, UsageErrc::unknown_option, "--bogus", HelpTopic::general},
      {{"convert"}, UsageErrc::missing_argument, "IN", HelpTopic::convert},
      {{"convert", "a"},
       UsageErrc::missing_argument,
       "-o/--output",
       HelpTopic::convert},
      {{"convert", "a", "b", "-o", "c.nc"},
       UsageErrc::extra_argument,
       "b",
       HelpTopic::convert},
      {{"convert", "a", "-o"},
       UsageErrc::missing_value,
       "--output",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--quiet=yes"},
       UsageErrc::unexpected_value,
       "--quiet",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--crs", "EPSG:1", "--crs", "EPSG:2"},
       UsageErrc::repeated_option,
       "--crs",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--units", "m"},
       UsageErrc::unknown_option,
       "--units",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.txt"},
       UsageErrc::format_mismatch,
       "c.txt",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.csv", "--format", "json"},
       UsageErrc::format_mismatch,
       "c.csv",
       HelpTopic::convert},
      {{"convert", "a", "-o", "-"},
       UsageErrc::format_mismatch,
       "-",
       HelpTopic::convert},
      {{"convert", "a", "-o", "-", "--format", "netcdf"},
       UsageErrc::format_mismatch,
       "-",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--format", "xml"},
       UsageErrc::bad_value,
       "--format",
       HelpTopic::convert},
      {{"convert", "a", "-o", ""},
       UsageErrc::bad_value,
       "--output",
       HelpTopic::convert},
      {{"convert", "", "-o", "c.nc"},
       UsageErrc::bad_value,
       "IN",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--stations", "1,1"},
       UsageErrc::bad_value,
       "--stations",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--stations", "1,,2"},
       UsageErrc::bad_value,
       "--stations",
       HelpTopic::convert},
      // An index past std::size_t.
      {{"convert", "a", "-o", "c.nc", "--stations", "99999999999999999999"},
       UsageErrc::bad_value,
       "--stations",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--stations", "-1"},
       UsageErrc::bad_value,
       "--stations",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--stations", ""},
       UsageErrc::bad_value,
       "--stations",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--crs", "4326"},
       UsageErrc::bad_value,
       "--crs",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--crs", "EPSG:0"},
       UsageErrc::bad_value,
       "--crs",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--crs", "EPSG:x"},
       UsageErrc::bad_value,
       "--crs",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--station-axes", "swapped"},
       UsageErrc::bad_value,
       "--station-axes",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--cold-start", "20260901000000"},
       UsageErrc::bad_value,
       "--cold-start",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--cold-start", "yesterday"},
       UsageErrc::bad_value,
       "--cold-start",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--kind", "61"},
       UsageErrc::bad_value,
       "--kind",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--layer", "0"},
       UsageErrc::bad_value,
       "--layer",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--variable="},
       UsageErrc::bad_value,
       "--variable",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--station-file", ""},
       UsageErrc::bad_value,
       "--station-file",
       HelpTopic::convert},
      {{"convert", "a", "-o", "c.nc", "--diagnostics", "xml"},
       UsageErrc::bad_value,
       "--diagnostics",
       HelpTopic::convert},
      {{"hwm-stats"},
       UsageErrc::missing_argument,
       "FILE",
       HelpTopic::hwm_stats},
      {{"hwm-stats", "x"},
       UsageErrc::missing_argument,
       "--units",
       HelpTopic::hwm_stats},
      {{"hwm-stats", "x", "--units", "yd"},
       UsageErrc::bad_value,
       "--units",
       HelpTopic::hwm_stats},
      {{"hwm-stats", "x", "--units", "m", "--format", "csv"},
       UsageErrc::bad_value,
       "--format",
       HelpTopic::hwm_stats},
      {{"hwm-stats", "x", "--units", "m", "--breaks", "1,2,3"},
       UsageErrc::bad_value,
       "--breaks",
       HelpTopic::hwm_stats},
      {{"hwm-stats", "x", "--units", "m", "--breaks", "3,2,1,0,-1,-2,-3"},
       UsageErrc::bad_value,
       "--breaks",
       HelpTopic::hwm_stats},
      {{"hwm-stats", "x", "--units", "m", "--breaks", "1,2,3,4,5,6,nan"},
       UsageErrc::bad_value,
       "--breaks",
       HelpTopic::hwm_stats},
      {{"hwm-stats", "x", "--units", "m", "--breaks", "1,2,3,4,5,6,1e400"},
       UsageErrc::bad_value,
       "--breaks",
       HelpTopic::hwm_stats},
      {{"hwm-stats", "x", "--units", "m", "--with-intercept=1"},
       UsageErrc::unexpected_value,
       "--with-intercept",
       HelpTopic::hwm_stats},
      // MetOceanHWMStats's spellings get the v5 one.
      {{"hwm-stats", "-f", "x"},
       UsageErrc::legacy_option,
       "-f",
       HelpTopic::hwm_stats},
      {{"hwm-stats", "--filename=x"},
       UsageErrc::legacy_option,
       "--filename",
       HelpTopic::hwm_stats},
      {{"hwm-stats", "x", "-z"},
       UsageErrc::legacy_option,
       "-z",
       HelpTopic::hwm_stats},
  }));
  CAPTURE(row.args);
  const auto command = mov::cli::to_command(row.args);
  REQUIRE(not command.has_value());
  CHECK(command.error().code == row.code);
  CHECK(command.error().subject == row.subject);
  CHECK(command.error().topic == row.topic);
}

TEST_CASE("to_command: a bad value names what was given and what is taken",
          "[cli][to_command]") {
  const UsageError v4_time = usage_of(
      {"convert", "a", "-o", "b.nc", "--cold-start", "20150701000000"});
  CHECK(v4_time.value == "20150701000000");
  CHECK(v4_time.expected.find("yyyyMMddhhmmss") != std::string::npos);
  const UsageError plain_time =
      usage_of({"convert", "a", "-o", "b.nc", "--cold-start", "noon"});
  CHECK(plain_time.expected.find("yyyyMMddhhmmss") == std::string::npos);
  const UsageError mismatch =
      usage_of({"convert", "a", "-o", "b.csv", "--format", "imeds"});
  CHECK(mismatch.expected == "the extension says csv and --format says imeds");
  const UsageError legacy = usage_of({"hwm-stats", "-z"});
  CHECK(legacy.expected == "leave it out, the fit goes through the origin");
}

TEST_CASE("StationIndices refuses a repeated index", "[cli][to_command]") {
  CHECK(StationIndices::make({}).has_value());
  CHECK(StationIndices::make({3, 1, 2}).has_value());
  CHECK(not StationIndices::make({3, 1, 3}).has_value());
  const auto kept =
      StationIndices::make({3, 1, 2}).transform([](const StationIndices& k) {
        return std::vector<std::size_t>(k.values().begin(), k.values().end());
      });
  CHECK(kept == std::optional{std::vector<std::size_t>{3, 1, 2}});
}

TEST_CASE("requested_diagnostics finds --diagnostics json anywhere",
          "[cli][to_command]") {
  const std::vector<std::string_view> spaced{"convert", "--bogus",
                                             "--diagnostics", "json"};
  const std::vector<std::string_view> joined{"--diagnostics=json"};
  const std::vector<std::string_view> text{"convert", "--diagnostics", "text"};
  const std::vector<std::string_view> dangling{"--diagnostics"};
  CHECK(mov::cli::requested_diagnostics(spaced) == DiagnosticsFormat::json);
  CHECK(mov::cli::requested_diagnostics(joined) == DiagnosticsFormat::json);
  CHECK(mov::cli::requested_diagnostics(text) == DiagnosticsFormat::text);
  CHECK(mov::cli::requested_diagnostics(dangling) == DiagnosticsFormat::text);
}

TEST_CASE("kind_token spells each ADCIRC kind", "[cli][to_command]") {
  CHECK(mov::cli::kind_token(mov::io::AdcircKind::elevation) == "elevation");
  CHECK(mov::cli::kind_token(mov::io::AdcircKind::velocity) == "velocity");
  CHECK(mov::cli::kind_token(mov::io::AdcircKind::pressure) == "pressure");
  CHECK(mov::cli::kind_token(mov::io::AdcircKind::wind) == "wind");
  CHECK(mov::cli::kind_token(mov::io::AdcircKind::ice) == "ice");
  CHECK(mov::cli::kind_token(mov::io::AdcircKind::water_level_correction) ==
        "water-level-correction");
}
