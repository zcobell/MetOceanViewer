// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/error.hpp"
#include "mov/io/projection.hpp"
#include "mov/io/warning.hpp"

/// What Add data asks of a file of an ADCIRC run (docs/phase6-design.md
/// section 2.1), and what it makes of the answers. Only values: the file is
/// looked at elsewhere, and what was found is given to the form.
namespace mov::view {

// ---- What was found ----

/// An ASCII output file, whose stations are in a file of their own.
struct AsciiRun {
  io::AdcircAsciiOutline found;
  /// What it holds: one of kinds_of(its columns), which the user chooses.
  io::AdcircKind kind;
  /// The unit of its heights, which the file does not say: feet when the run
  /// was in English units. Of no other kind.
  core::LengthUnit heights = core::LengthUnit::meter;
  std::optional<std::filesystem::path> station_file{};
  friend bool operator==(const AsciiRun&, const AsciiRun&) = default;
};
/// A netCDF output file.
struct NetcdfRun {
  io::AdcircNcOutline found;
  /// Automatic until the user says which of x and y is the longitude.
  io::AxisOrder axes = io::AxisOrder::automatic;
  friend bool operator==(const NetcdfRun&, const NetcdfRun&) = default;
};
using RunFile = std::variant<AsciiRun, NetcdfRun>;

/// The kinds that a file with `columns` value columns can hold, the usual one
/// first; none for a number of columns that ADCIRC does not write.
[[nodiscard]] std::vector<io::AdcircKind> kinds_of(std::size_t columns);
/// The one of them that the name of the file says ("ivan_fort.71"), else the
/// usual one. Precondition: kinds_of(columns) is not empty.
[[nodiscard]] io::AdcircKind likely_kind(std::string_view file_name,
                                         std::size_t columns);
[[nodiscard]] std::string_view kind_label(io::AdcircKind kind) noexcept;

// ---- What the user answers ----

/// The datum of the water levels, or that nobody states one.
struct DatumAnswer {
  std::optional<core::VerticalDatum> stated;
  friend bool operator==(const DatumAnswer&, const DatumAnswer&) = default;
};
/// The start of the run in UTC, as typed.
struct StartEntry {
  std::string date{};
  std::string time{};
  friend bool operator==(const StartEntry&, const StartEntry&) = default;
};
/// `time` as the two fields show it, to the minute.
[[nodiscard]] StartEntry start_entry(core::Time time);

/// What the files of one run have in common.
struct RunAnswers {
  /// The number of the coordinate system (EPSG), as typed.
  std::string crs;
  /// None while the user has not answered. Asked only of water levels.
  std::optional<DatumAnswer> datum{};
  /// Of the files that do not say it.
  StartEntry start{};
  friend bool operator==(const RunAnswers&, const RunAnswers&) = default;
};
/// What a form starts with when nothing was answered before: longitudes and
/// latitudes.
[[nodiscard]] RunAnswers first_answers();

// ---- Where the stations are ----

/// What says where the stations of a file are. A worker answers it, as that
/// reads files and projects every position.
struct PlaceQuestion {
  /// Of an ASCII output.
  std::optional<std::filesystem::path> station_file;
  core::Epsg crs;
  io::AxisOrder axes;
  friend bool operator==(const PlaceQuestion&, const PlaceQuestion&) = default;
};
/// Why the coordinate system is not that of the stations.
enum class CrsFault : std::uint8_t {
  /// No coordinate system of positions on the ground has the number.
  unknown,
  /// PROJ's database cannot be opened, so none but 4326 can be used.
  no_database,
  /// It is in degrees, and the stations are not.
  not_degrees,
  /// It is a grid in units of length, and the stations look like degrees.
  not_a_grid,
  /// A station has no place in it.
  no_place,
};
struct PlaceAnswer {
  PlaceQuestion asked;
  /// What the coordinate system is, when it is one.
  std::optional<io::CrsInfo> crs{};
  /// How many stations the station file has.
  std::optional<std::size_t> stations{};
  /// The first station, as the file has it and on the map.
  std::optional<core::Xy> first{};
  std::optional<core::Location> placed{};
  /// io::Error: of the file that has the stations.
  std::optional<std::variant<CrsFault, io::Error>> fault{};
  /// `y` was taken as the longitude.
  bool exchanged = false;
  /// What the user should look at: the file says something else than the
  /// coordinate system, or not which of x and y is the longitude.
  std::vector<io::Warning> doubts{};
  friend bool operator==(const PlaceAnswer&, const PlaceAnswer&) = default;
};

// ---- The form ----

/// What is asked, in the order the pane has it.
enum class RunOption : std::uint8_t { station_file, crs, datum, cold_start };
inline constexpr std::array run_options{RunOption::station_file, RunOption::crs,
                                        RunOption::datum,
                                        RunOption::cold_start};
enum class OptionState : std::uint8_t {
  /// Answered, or not asked of this file.
  answered,
  missing,
  /// A worker looks whether the stations are there.
  checking,
  wrong,
};

struct RunForm {
  RunFile file;
  RunAnswers run;
  /// The answer that came last, which may be of an earlier question.
  std::optional<PlaceAnswer> places{};
  /// What the reader refused, until another answer is given to it.
  struct Refusal {
    RunOption option;
    io::Error error;
    friend bool operator==(const Refusal&, const Refusal&) = default;
  };
  std::optional<Refusal> refused{};
  friend bool operator==(const RunForm&, const RunForm&) = default;
};

/// The form of `file`, with the answers given last but the start: that is never
/// carried to another run by itself.
[[nodiscard]] RunForm run_form(RunFile file, RunAnswers answers);

[[nodiscard]] io::AdcircKind kind_of(const RunForm& form);
/// The stations and the times of the file.
[[nodiscard]] std::size_t station_count_of(const RunForm& form);
[[nodiscard]] const io::AdcircSteps& steps_of(const RunForm& form);
/// Whether the values are heights: a water level, or a correction of it.
[[nodiscard]] bool holds_heights(const RunForm& form);
/// The start that the file states, which is then shown and not asked.
[[nodiscard]] std::optional<core::Time> own_start(const RunForm& form);
/// That, or else the start entered; nullopt when that is no date and time.
[[nodiscard]] std::optional<core::Time> start_of(const RunForm& form);

/// The number typed, if it is one that a coordinate system can have.
[[nodiscard]] std::optional<core::Epsg> crs_of(const RunForm& form);
/// The question that the answers make; none while one it needs is missing.
[[nodiscard]] std::optional<PlaceQuestion> question_of(const RunForm& form);
/// form.places, when it is of that question.
[[nodiscard]] const PlaceAnswer* places_of(const RunForm& form);

/// The first and the last time of the data, once the start is known; nullopt
/// too when they are out of range or the file does not say them.
struct Cover {
  core::Time first;
  core::Time last;
  friend constexpr bool operator==(const Cover&, const Cover&) = default;
};
[[nodiscard]] std::optional<Cover> cover_of(const RunForm& form);

[[nodiscard]] OptionState state_of(const RunForm& form, RunOption option);
/// Whether the user must be asked. Not of a netCDF file that has the date of
/// its start, needs no datum, and whose stations are where it says.
[[nodiscard]] bool asks(const RunForm& form);

/// The option that a reader's `error` is about; none for a fault of the file.
[[nodiscard]] std::optional<RunOption> option_at_fault(const io::Error& error);

/// `form` with the coordinate system, the datum and the start of `from`; a file
/// that states its start keeps that. Never the station file: ADCIRC has a list
/// for each kind of output, and one of the same length in another order would
/// put the stations in the wrong places unseen.
[[nodiscard]] RunForm with_answers_of(RunForm form, const RunAnswers& from);

}  // namespace mov::view
