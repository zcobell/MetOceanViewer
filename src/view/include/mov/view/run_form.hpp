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

#include "mov/core/geo.hpp"
#include "mov/core/time.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/error.hpp"
#include "mov/io/projection.hpp"
#include "mov/io/warning.hpp"
#include "mov/view/run_answers.hpp"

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
  std::optional<std::filesystem::path> station_file{};
  friend bool operator==(const AsciiRun&, const AsciiRun&) = default;
};
/// A netCDF output file.
struct NetcdfRun {
  io::AdcircNcOutline found;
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
/// Where the stations are, or why they are not there.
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
  /// Each of x and y could be the longitude, as far as their values go.
  bool either_order = false;
  /// What the user should look at: the file says something else than the
  /// coordinate system, or not which of x and y is the longitude.
  std::vector<io::Warning> doubts{};
  /// Another thing to look at: this many stations are outside the part of the
  /// world that the coordinate system is for.
  std::size_t outside = 0;
  friend bool operator==(const PlaceAnswer&, const PlaceAnswer&) = default;
};

/// Whether the user should look at where the stations are.
[[nodiscard]] bool is_in_doubt(const PlaceAnswer& places) noexcept;

// ---- The form ----

/// What is asked, in the order the pane has it.
enum class RunQuestion : std::uint8_t {
  station_file,
  crs,
  units,
  datum,
  cold_start,
  /// What the time shift of an imported run was for (ImportedShift).
  time_shift
};
inline constexpr std::array run_questions{
    RunQuestion::station_file, RunQuestion::crs,
    RunQuestion::units,        RunQuestion::datum,
    RunQuestion::cold_start,   RunQuestion::time_shift};
enum class AnswerState : std::uint8_t {
  /// Answered, or not asked of this file.
  answered,
  missing,
  /// A worker looks whether the stations are there.
  checking,
  wrong,
};

/// What a time shift was for.
enum class ShiftMeant : std::uint8_t {
  /// To put right the time zone that the run was drawn in: it goes.
  time_zone,
  /// To move the run: it stays.
  the_run,
};
/// How much later a session of MetOceanViewer 4 drew the run. That program
/// took the start of a run for a time in the computer's own zone, which is
/// what many such shifts put right. Here the start is in UTC, so the same shift
/// would move the run off its place; only the user knows which it was.
struct ImportedShift {
  std::chrono::milliseconds by;
  /// None while the user has not answered.
  std::optional<ShiftMeant> meant{};
  friend bool operator==(const ImportedShift&, const ImportedShift&) = default;
};

struct RunForm {
  RunFile file;
  RunAnswers run;
  /// Which of x and y of the stations is the longitude: automatic until the
  /// user says it.
  io::AxisOrder axes = io::AxisOrder::automatic;
  std::optional<ImportedShift> shift{};
  /// The answer that came last, which may be of an earlier question.
  std::optional<PlaceAnswer> places{};
  /// What the reader refused, until that is answered in another way
  /// (without_mended).
  struct Refusal {
    RunQuestion question;
    io::Error error;
    friend bool operator==(const Refusal&, const Refusal&) = default;
  };
  std::optional<Refusal> refused{};
  friend bool operator==(const RunForm&, const RunForm&) = default;
};

[[nodiscard]] io::AdcircKind kind_of(const RunForm& form);
/// The stations and the times of the file.
[[nodiscard]] std::size_t station_count_of(const RunForm& form);
[[nodiscard]] const io::AdcircSteps& steps_of(const RunForm& form);
/// The first station of a netCDF file, as written; none for an ASCII one, or
/// one without stations.
[[nodiscard]] std::optional<core::Xy> first_station_of(const RunForm& form);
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
/// The units of the run, as far as the pane can say: what somebody who is
/// vouched for answered; else metric in degrees, where ADCIRC allows no other;
/// else what is remembered, or none.
[[nodiscard]] std::optional<Answer<io::AdcircUnits>> units_of(
    const RunForm& form);

/// How much later the run is drawn than its start says; 0 while that is not
/// answered.
[[nodiscard]] std::chrono::milliseconds later_of(const RunForm& form);

/// The first and the last time of the data, once the start is known; nullopt
/// too when they are out of range or the file does not say them.
struct Cover {
  core::Time first;
  core::Time last;
  friend constexpr bool operator==(const Cover&, const Cover&) = default;
};
[[nodiscard]] std::optional<Cover> cover_of(const RunForm& form);

/// Whether the pane asks `question` of this file, and so shows what is wrong
/// with the answer.
[[nodiscard]] bool is_asked(const RunForm& form, RunQuestion question);
[[nodiscard]] AnswerState state_of(const RunForm& form, RunQuestion question);

/// Whether the user must be asked. Not when the file says all that is asked of
/// it: its date and, for a netCDF file without water levels, positions that
/// EPSG 4326 fits.
[[nodiscard]] bool asks(const RunForm& form);
/// Whether a file with this form, complete, may be read though the user did not
/// see it: every answer is vouched for, and where the stations are is in no
/// doubt.
[[nodiscard]] bool may_go_unseen(const RunForm& form);

/// The question that a reader's `error` is about; none for a fault of the file,
/// or of an answer that this form does not ask for.
[[nodiscard]] std::optional<RunQuestion> question_at_fault(
    const RunForm& form, const io::Error& error);
/// Whether `error` is that the file, or its list of stations, does not have as
/// many stations as when it was looked into.
[[nodiscard]] bool is_of_station_count(const io::Error& error);

/// `form`, changed from `before`, without the refusal of an answer that is
/// another one now.
[[nodiscard]] RunForm without_mended(RunForm form, const RunForm& before);

// ---- From one form to another ----

/// What was asked in `form` and the user answered (is_entered); the rest is
/// blank.
[[nodiscard]] RunAnswers given_in(const RunForm& form);
/// `form` with what `given` has, as answers of the run (with_given). Never the
/// station file: ADCIRC has a list for each kind of output, and one of the same
/// length in another order would put the stations in the wrong places unseen.
[[nodiscard]] RunForm with_answers_of(const RunForm& form,
                                      const RunAnswers& given);

/// What is known of a file before it is looked into, from where it was listed:
/// a session of MetOceanViewer 4, for one.
struct RunSeed {
  /// Blank where nothing is known.
  RunAnswers answers{};
  std::optional<std::filesystem::path> station_file{};
  /// How much later it was drawn; none for not at all.
  std::optional<std::chrono::milliseconds> shift{};
  friend bool operator==(const RunSeed&, const RunSeed&) = default;
};
/// `form` with the answers of `seed`, which are then the file's own. What its
/// shift was for is still to ask.
[[nodiscard]] RunForm seeded(RunForm form, const RunSeed& seed);

/// The form `found` of a file that was looked into again, with what was
/// answered `before`.
[[nodiscard]] RunForm answered_before(RunForm found, const RunForm& before);

}  // namespace mov::view
