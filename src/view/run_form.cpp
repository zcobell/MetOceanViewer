// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/run_form.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/ascii.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/cf_time.hpp"
#include "mov/io/error.hpp"
#include "mov/io/projection.hpp"
#include "mov/view/civil_time.hpp"
#include "mov/view/run_answers.hpp"

namespace mov::view {

namespace {

using io::AdcircKind;
using io::FormatErrc;

struct KindInfo {
  AdcircKind kind;
  std::string_view label;
  /// What ADCIRC's name of the file has, "fort.61" for one.
  std::string_view mark;
};
/// The usual one of each number of columns before the others of it.
constexpr std::array kind_table{
    KindInfo{
        .kind = AdcircKind::elevation, .label = "Water level", .mark = ".61"},
    KindInfo{.kind = AdcircKind::velocity, .label = "Current", .mark = ".62"},
    KindInfo{
        .kind = AdcircKind::pressure, .label = "Air pressure", .mark = ".71"},
    KindInfo{.kind = AdcircKind::wind, .label = "Wind", .mark = ".72"},
    KindInfo{.kind = AdcircKind::ice, .label = "Ice", .mark = ".91"},
    // Its name ends in .61 too, so it is looked for first.
    KindInfo{.kind = AdcircKind::water_level_correction,
             .label = "Level correction",
             .mark = "dynamicwaterlevelcorrection"}};

/// The errors of a reader that another answer can mend.
struct AnswerError {
  FormatErrc code;
  RunQuestion question;
};
constexpr std::array answer_errors{
    AnswerError{.code = FormatErrc::cold_start_required,
                .question = RunQuestion::cold_start},
    AnswerError{.code = FormatErrc::time_out_of_range,
                .question = RunQuestion::cold_start},
    AnswerError{.code = FormatErrc::bad_coordinates,
                .question = RunQuestion::crs},
    AnswerError{.code = FormatErrc::unsupported_crs,
                .question = RunQuestion::crs},
    AnswerError{.code = FormatErrc::projection_unavailable,
                .question = RunQuestion::crs}};

[[nodiscard]] std::string lower(std::string_view text) {
  std::string out{text};
  std::ranges::transform(out, out.begin(), core::ascii::to_lower);
  return out;
}

[[nodiscard]] const AsciiRun* ascii_of(const RunForm& form) {
  return std::get_if<AsciiRun>(&form.file);
}
[[nodiscard]] const NetcdfRun* netcdf_of(const RunForm& form) {
  return std::get_if<NetcdfRun>(&form.file);
}

[[nodiscard]] bool is_refused(const RunForm& form, RunQuestion question) {
  return form.refused and form.refused->question == question;
}

[[nodiscard]] AnswerState station_file_state(const RunForm& form) {
  const AsciiRun* const ascii = ascii_of(form);
  if (ascii == nullptr) {
    return AnswerState::answered;  // it is not asked
  }
  if (not ascii->station_file) {
    return AnswerState::missing;
  }
  const PlaceAnswer* const places = places_of(form);
  if (places == nullptr) {
    // Without a coordinate system nobody looks.
    return question_of(form) ? AnswerState::checking : AnswerState::answered;
  }
  const bool unreadable =
      places->fault and std::holds_alternative<io::Error>(*places->fault);
  const bool of_another =
      places->stations and *places->stations != ascii->found.header.stations;
  return unreadable or of_another ? AnswerState::wrong : AnswerState::answered;
}

[[nodiscard]] AnswerState crs_state(const RunForm& form) {
  if (core::ascii::trim(form.run.crs.value).empty()) {
    return AnswerState::missing;
  }
  if (not crs_of(form)) {
    return AnswerState::wrong;
  }
  if (not question_of(form)) {
    return AnswerState::answered;
  }
  const PlaceAnswer* const places = places_of(form);
  if (places == nullptr) {
    return AnswerState::checking;
  }
  // The stations of a netCDF file are in the file itself, which was read.
  const bool wrong =
      places->fault and (std::holds_alternative<CrsFault>(*places->fault) or
                         netcdf_of(form) != nullptr);
  return wrong ? AnswerState::wrong : AnswerState::answered;
}

[[nodiscard]] AnswerState start_state(const RunForm& form) {
  if (core::ascii::trim(form.run.start.value.date).empty()) {
    return AnswerState::missing;
  }
  const io::AdcircSteps& steps = steps_of(form);
  const bool counted = steps.first and steps.last;
  return not start_of(form) or (counted and not cover_of(form))
             ? AnswerState::wrong
             : AnswerState::answered;
}

/// Whether the coordinate system is known to be of longitudes and latitudes.
[[nodiscard]] bool is_in_degrees(const RunForm& form) {
  const auto crs = crs_of(form);
  const auto& places = form.places;
  return crs == core::Epsg::wgs84() or
         (places and places->crs and places->asked.crs == crs and
          places->crs->kind == io::CrsKind::geographic);
}

/// Who answered `question`, which is asked of `form`; nobody, while it is not
/// answered.
[[nodiscard]] AnsweredBy answered_by(const RunForm& form,
                                     RunQuestion question) {
  const auto by = [](const auto& answer) {
    return answer ? answer->by : AnsweredBy::preset;
  };
  switch (question) {
    case RunQuestion::station_file:
      // This file's own, whoever chose it: it is handed to no other.
      return AnsweredBy::file;
    case RunQuestion::crs:
      return form.run.crs.by;
    case RunQuestion::units:
      return by(units_of(form));
    case RunQuestion::datum:
      return by(form.run.datum);
    case RunQuestion::time_shift:
      return form.shift and form.shift->meant ? AnsweredBy::user
                                              : AnsweredBy::preset;
    case RunQuestion::cold_start:
      break;
  }
  return form.run.start.by;
}

/// Whether what was answered to `question` is the same in both.
[[nodiscard]] bool same_answer(const RunForm& a, const RunForm& b,
                               RunQuestion question) {
  switch (question) {
    case RunQuestion::station_file:
    case RunQuestion::crs:
      // Any of the station file, the system and the order can put a station
      // where there is no place.
      return question_of(a) == question_of(b);
    case RunQuestion::units:
      return units_of(a) == units_of(b);
    case RunQuestion::datum:
      return a.run.datum == b.run.datum;
    case RunQuestion::time_shift:
      return a.shift == b.shift;
    case RunQuestion::cold_start:
      break;
  }
  return a.run.start.value == b.run.start.value;
}

}  // namespace

std::vector<AdcircKind> kinds_of(std::size_t columns) {
  return core::to_vector(kind_table | std::views::transform(&KindInfo::kind) |
                         std::views::filter([columns](AdcircKind kind) {
                           return io::column_count(kind) == columns;
                         }));
}

AdcircKind likely_kind(std::string_view file_name, std::size_t columns) {
  const std::string name = lower(file_name);
  const std::vector<AdcircKind> fitting = kinds_of(columns);
  const auto says = [&](const KindInfo& info) {
    return name.contains(info.mark) and
           std::ranges::contains(fitting, info.kind);
  };
  // Backwards: the level correction's name has water level's mark too.
  const auto backwards = kind_table | std::views::reverse;
  const auto named = std::ranges::find_if(backwards, says);
  return named != backwards.end() ? named->kind : fitting.front();
}

std::string_view kind_label(AdcircKind kind) noexcept {
  // An array's iterator is a pointer in some libraries and a class in others.
  const std::span kinds{kind_table};
  const auto found = std::ranges::find(kinds, kind, &KindInfo::kind);
  return found->label;
}

AdcircKind kind_of(const RunForm& form) {
  return std::visit(
      core::Overloaded{[](const AsciiRun& run) { return run.kind; },
                       [](const NetcdfRun& run) { return run.found.kind; }},
      form.file);
}

std::size_t station_count_of(const RunForm& form) {
  return std::visit(
      core::Overloaded{
          [](const AsciiRun& run) { return run.found.header.stations; },
          [](const NetcdfRun& run) { return run.found.stations; }},
      form.file);
}

const io::AdcircSteps& steps_of(const RunForm& form) {
  return std::visit(
      [](const auto& run) -> const io::AdcircSteps& { return run.found.steps; },
      form.file);
}

std::optional<core::Xy> first_station_of(const RunForm& form) {
  const auto* const netcdf = std::get_if<NetcdfRun>(&form.file);
  return netcdf != nullptr ? netcdf->found.first : std::nullopt;
}

std::optional<core::Time> own_start(const RunForm& form) {
  const NetcdfRun* const run = netcdf_of(form);
  if (run == nullptr or not run->found.time_units) {
    return std::nullopt;
  }
  return run->found.time_units->parsed.transform(
      [](const io::CfTimeUnits& units) { return units.epoch; });
}

std::optional<core::Time> start_of(const RunForm& form) {
  if (const auto own = own_start(form)) {
    return own;
  }
  const auto typed = parse_civil_time(form.run.start.value.date + ' ' +
                                      form.run.start.value.time);
  return typed.transform([](const WallTime& wall) {
    return core::Time{std::chrono::sys_days{wall.date} + wall.time_of_day};
  });
}

std::optional<core::Epsg> crs_of(const RunForm& form) {
  const std::string_view text = core::ascii::trim(form.run.crs.value);
  int code = 0;
  const char* const begin = std::to_address(text.begin());
  const char* const end = std::to_address(text.end());
  const auto [stopped, error] = std::from_chars(begin, end, code);
  if (error != std::errc{} or stopped != end) {
    return std::nullopt;
  }
  const auto crs = core::Epsg::make(code);
  return crs ? std::optional{*crs} : std::nullopt;
}

std::optional<PlaceQuestion> question_of(const RunForm& form) {
  const auto crs = crs_of(form);
  if (not crs) {
    return std::nullopt;
  }
  return std::visit(
      core::Overloaded{
          [&](const AsciiRun& run) -> std::optional<PlaceQuestion> {
            if (not run.station_file) {
              return std::nullopt;
            }
            return PlaceQuestion{.station_file = run.station_file,
                                 .crs = *crs,
                                 .axes = form.axes};
          },
          [&](const NetcdfRun&) -> std::optional<PlaceQuestion> {
            return PlaceQuestion{
                .station_file = std::nullopt, .crs = *crs, .axes = form.axes};
          }},
      form.file);
}

const PlaceAnswer* places_of(const RunForm& form) {
  return form.places and question_of(form) == form.places->asked ? &*form.places
                                                                 : nullptr;
}

std::chrono::milliseconds later_of(const RunForm& form) {
  return form.shift and form.shift->meant == ShiftMeant::the_run
             ? form.shift->by
             : std::chrono::milliseconds{0};
}

std::optional<Cover> cover_of(const RunForm& form) {
  const io::AdcircSteps& steps = steps_of(form);
  const auto start = start_of(form);
  if (not start or not steps.first or not steps.last) {
    return std::nullopt;
  }
  constexpr std::chrono::milliseconds unit{1};
  const auto first = core::checked_time(steps.first->count(), unit, *start);
  const auto last = core::checked_time(steps.last->count(), unit, *start);
  return first and last ? std::optional{Cover{.first = *first, .last = *last}}
                        : std::nullopt;
}

std::optional<Answer<io::AdcircUnits>> units_of(const RunForm& form) {
  if (form.run.units and is_vouched_for(form.run.units->by)) {
    return form.run.units;
  }
  if (is_in_degrees(form)) {
    return Answer{.value = io::AdcircUnits::metric, .by = AnsweredBy::preset};
  }
  return form.run.units;
}

bool is_in_doubt(const PlaceAnswer& places) noexcept {
  return not places.doubts.empty() or places.outside > 0;
}

bool is_asked(const RunForm& form, RunQuestion question) {
  switch (question) {
    case RunQuestion::station_file:
    case RunQuestion::units:
      return ascii_of(form) != nullptr;
    case RunQuestion::crs:
      return true;
    case RunQuestion::datum:
      return kind_of(form) == AdcircKind::elevation;
    case RunQuestion::time_shift:
      return form.shift.has_value();
    case RunQuestion::cold_start:
      break;
  }
  return not own_start(form);
}

AnswerState state_of(const RunForm& form, RunQuestion question) {
  if (not is_asked(form, question)) {
    return AnswerState::answered;
  }
  if (is_refused(form, question)) {
    return AnswerState::wrong;
  }
  switch (question) {
    case RunQuestion::station_file:
      return station_file_state(form);
    case RunQuestion::crs:
      return crs_state(form);
    case RunQuestion::units:
      return units_of(form) ? AnswerState::answered : AnswerState::missing;
    case RunQuestion::datum:
      return form.run.datum ? AnswerState::answered : AnswerState::missing;
    case RunQuestion::time_shift:
      return form.shift and form.shift->meant ? AnswerState::answered
                                              : AnswerState::missing;
    case RunQuestion::cold_start:
      break;
  }
  return start_state(form);
}

bool asks(const RunForm& form) {
  const PlaceAnswer* const places = places_of(form);
  return (places != nullptr and is_in_doubt(*places)) or
         not std::ranges::all_of(run_questions, [&](RunQuestion question) {
           return state_of(form, question) == AnswerState::answered and
                  (not is_asked(form, question) or
                   answered_by(form, question) == AnsweredBy::file);
         });
}

bool may_go_unseen(const RunForm& form) {
  const PlaceAnswer* const places = places_of(form);
  return places != nullptr and not is_in_doubt(*places) and
         std::ranges::all_of(run_questions, [&](RunQuestion question) {
           return not is_asked(form, question) or
                  is_vouched_for(answered_by(form, question));
         });
}

std::optional<RunQuestion> question_at_fault(const RunForm& form,
                                             const io::Error& error) {
  const auto* const format = std::get_if<io::FormatError>(&error);
  if (format == nullptr) {
    return std::nullopt;
  }
  const std::span errors{answer_errors};
  const auto found =
      std::ranges::find(errors, format->code, &AnswerError::code);
  return found != errors.end() and is_asked(form, found->question)
             ? std::optional{found->question}
             : std::nullopt;
}

bool is_of_station_count(const io::Error& error) {
  const auto* const format = std::get_if<io::FormatError>(&error);
  return format != nullptr and
         format->code == FormatErrc::station_count_mismatch;
}

RunForm without_mended(RunForm form, const RunForm& before) {
  if (form.refused and not same_answer(form, before, form.refused->question)) {
    form.refused.reset();
  }
  return form;
}

RunAnswers given_in(const RunForm& form) {
  const auto gives = [&form](RunQuestion question) {
    return is_asked(form, question) and is_entered(answered_by(form, question));
  };
  RunAnswers given;
  if (gives(RunQuestion::crs) and crs_of(form)) {
    given.crs = form.run.crs;
  }
  if (gives(RunQuestion::units)) {
    given.units = units_of(form);
  }
  if (gives(RunQuestion::datum)) {
    given.datum = form.run.datum;
  }
  if (gives(RunQuestion::cold_start)) {
    given.start = form.run.start;
  }
  return given;
}

RunForm with_answers_of(const RunForm& form, const RunAnswers& given) {
  RunForm next = form;
  next.run = with_given(std::move(next.run), given, AnsweredBy::run);
  return without_mended(std::move(next), form);
}

RunForm seeded(RunForm form, const RunSeed& seed) {
  if (not core::ascii::trim(seed.answers.crs.value).empty()) {
    // Over what the file seemed to say: where it was listed, somebody said it.
    form.run.crs.by = AnsweredBy::preset;
  }
  form.run = with_given(std::move(form.run), seed.answers, AnsweredBy::file);
  if (auto* const ascii = std::get_if<AsciiRun>(&form.file);
      ascii != nullptr and seed.station_file) {
    ascii->station_file = seed.station_file;
  }
  if (seed.shift) {
    form.shift = ImportedShift{.by = *seed.shift};
  }
  return form;
}

RunForm answered_before(RunForm found, const RunForm& before) {
  found.run = before.run;
  found.axes = before.axes;
  found.shift = before.shift;
  const AsciiRun* const was = ascii_of(before);
  auto* const is = std::get_if<AsciiRun>(&found.file);
  if (was != nullptr and is != nullptr) {
    is->station_file = was->station_file;
    if (io::column_count(was->kind) == is->found.header.columns) {
      is->kind = was->kind;
    }
  }
  return found;
}

}  // namespace mov::view
