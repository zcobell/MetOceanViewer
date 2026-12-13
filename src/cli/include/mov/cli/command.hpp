// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What a `metocean-data` command line asks for, as typed values
// (docs/providers-design.md section 9, docs/cli.md). to_command makes a
// Command from the arguments; every value in it has been parsed, so the
// commands that execute it never see text where a number, a unit or a time
// belongs. What can only be checked against an input file (whether an option
// applies to the kind of file, whether a station index exists) is checked by
// the command once it has looked at the file, and is a usage error as well.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/station_netcdf.hpp"

namespace mov::cli {

/// How diagnostics go to standard error: one line of text each
/// (`metocean-data: warning: ...`) or one JSON object per line.
enum class DiagnosticsFormat : std::uint8_t { text, json };

/// Whether warnings are shown. Errors always are.
enum class Verbosity : std::uint8_t { normal, quiet };

struct DiagnosticsOptions {
  DiagnosticsFormat format{DiagnosticsFormat::text};
  Verbosity verbosity{Verbosity::normal};
  friend constexpr bool operator==(const DiagnosticsOptions&,
                                   const DiagnosticsOptions&) = default;
};

/// The series formats `convert` writes.
enum class OutputFormat : std::uint8_t { netcdf, imeds, csv, json };

/// The text formats among them: the ones that can go to standard output.
enum class TextFormat : std::uint8_t { imeds, csv, json };

/// The text format an output format is, or nullopt for station netCDF
/// (binary).
[[nodiscard]] std::optional<TextFormat> text_format(OutputFormat format);

/// A file, written atomically: the target is either untouched or complete.
struct FileOutput {
  std::filesystem::path path;
  OutputFormat format;
  friend bool operator==(const FileOutput&, const FileOutput&) = default;
};

/// Standard output (`-o -`), buffered whole and written only on success.
/// Station netCDF is binary and cannot go there, so the type holds a text
/// format only.
struct StdoutOutput {
  TextFormat format;
  friend constexpr bool operator==(const StdoutOutput&,
                                   const StdoutOutput&) = default;
};

using Output = std::variant<FileOutput, StdoutOutput>;

/// Distinct 0-based station indices, in the order given. Whether each is
/// below the station count of the input is checked once the input is open.
class StationIndices {
 public:
  /// nullopt when an index appears twice.
  [[nodiscard]] static std::optional<StationIndices> make(
      std::vector<std::size_t> indices);

  [[nodiscard]] std::span<const std::size_t> values() const& noexcept {
    return indices_;
  }
  std::span<const std::size_t> values() const&& = delete;

  friend bool operator==(const StationIndices&,
                         const StationIndices&) = default;

 private:
  explicit StationIndices(std::vector<std::size_t> indices)
      : indices_{std::move(indices)} {}

  std::vector<std::size_t> indices_;
};

/// `--stations all` or `--stations 0,3,7`.
using StationChoice = std::variant<io::AllStations, StationIndices>;

/// `metocean-data convert IN -o OUT ...`: a station series file of any kind
/// the io readers detect, written as station netCDF, IMEDS, CSV or series
/// JSON. The options after `output` apply to some kinds of input only; an
/// option given for an input it does not apply to is a usage error, never
/// ignored. Absent means "not given".
struct ConvertCommand {
  std::filesystem::path input;
  Output output;
  /// Model files: which stations (default: all of them).
  std::optional<StationChoice> stations{};
  /// Model files: the CRS of the station coordinates (the files do not say).
  std::optional<core::Epsg> crs{};
  /// ADCIRC: the start of the model clock.
  std::optional<core::Time> cold_start{};
  /// ADCIRC ASCII: the station file that names the output's stations.
  std::optional<std::filesystem::path> station_file{};
  /// ADCIRC: which output the file is (ASCII: required; netCDF: default
  /// the first the file has).
  std::optional<io::AdcircKind> kind{};
  /// D-Flow FM: the variable, by its name in the file or a derived token.
  std::optional<std::string> variable{};
  /// D-Flow FM: the layer of a layered variable, from 1.
  std::optional<std::size_t> layer{};
  friend bool operator==(const ConvertCommand&,
                         const ConvertCommand&) = default;
};

/// How `hwm-stats` prints its report.
enum class ReportFormat : std::uint8_t { text, json };

/// The seven error class breaks of `hwm-stats`: the numbers as the user gave
/// them (in the report's unit, reported back exactly) and the classes they
/// make.
class ClassBreaks {
 public:
  using Values = std::array<double, 7>;

  /// The breaks `values` in `unit`, or why they make no classes.
  [[nodiscard]] static std::expected<ClassBreaks, core::ClassBreaksError> make(
      const Values& values, core::LengthUnit unit);

  /// -5, -3.5, -1.5, 0, 1.5, 3.5, 5 ft for feet; -1.5, -1, -0.5, 0, 0.5, 1,
  /// 1.5 m otherwise.
  [[nodiscard]] static ClassBreaks default_for(core::LengthUnit unit);

  [[nodiscard]] const Values& as_given() const& noexcept { return values_; }
  const Values& as_given() const&& = delete;
  [[nodiscard]] const core::ErrorClasses& classes() const& noexcept {
    return classes_;
  }
  const core::ErrorClasses& classes() const&& = delete;

  friend bool operator==(const ClassBreaks&, const ClassBreaks&) = default;

 private:
  ClassBreaks(const Values& values, const core::ErrorClasses& classes)
      : values_{values}, classes_{classes} {}

  Values values_;
  core::ErrorClasses classes_;
};

/// `metocean-data hwm-stats FILE --units ft|m ...`: the statistics of a
/// high-water-mark file (what MetOceanHWMStats printed, docs/cli.md).
struct HwmStatsCommand {
  std::filesystem::path input;
  /// The unit of the ground, observed and modeled columns. Required: the
  /// file does not say, and lengths are reported in it.
  core::LengthUnit unit;
  core::Intercept intercept;
  /// From `--breaks` (in `unit`) or the default of the unit.
  ClassBreaks breaks;
  ReportFormat format;
  friend bool operator==(const HwmStatsCommand&,
                         const HwmStatsCommand&) = default;
};

/// Which help text `--help` prints.
enum class HelpTopic : std::uint8_t { general, convert, hwm_stats };

struct ShowHelp {
  HelpTopic topic;
  friend constexpr bool operator==(ShowHelp, ShowHelp) = default;
};

struct ShowVersion {
  friend constexpr bool operator==(ShowVersion, ShowVersion) = default;
};

using Action =
    std::variant<ShowHelp, ShowVersion, ConvertCommand, HwmStatsCommand>;

struct Command {
  Action action;
  DiagnosticsOptions diagnostics{};
  friend bool operator==(const Command&, const Command&) = default;
};

}  // namespace mov::cli
