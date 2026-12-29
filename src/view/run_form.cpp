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
#include "mov/view/civil_time.hpp"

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
struct OptionError {
  FormatErrc code;
  RunOption option;
};
constexpr std::array option_errors{
    OptionError{.code = FormatErrc::cold_start_required,
                .option = RunOption::cold_start},
    OptionError{.code = FormatErrc::time_out_of_range,
                .option = RunOption::cold_start},
    OptionError{.code = FormatErrc::station_count_mismatch,
                .option = RunOption::station_file},
    OptionError{.code = FormatErrc::bad_coordinates, .option = RunOption::crs},
    OptionError{.code = FormatErrc::unsupported_crs, .option = RunOption::crs},
    OptionError{.code = FormatErrc::projection_unavailable,
                .option = RunOption::crs}};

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

[[nodiscard]] bool is_refused(const RunForm& form, RunOption option) {
  return form.refused and form.refused->option == option;
}

[[nodiscard]] OptionState station_file_state(const RunForm& form) {
  const AsciiRun* const ascii = ascii_of(form);
  if (ascii == nullptr) {
    return OptionState::answered;
  }
  if (not ascii->station_file) {
    return OptionState::missing;
  }
  const PlaceAnswer* const places = places_of(form);
  if (places == nullptr) {
    // Without a coordinate system nobody looks.
    return question_of(form) ? OptionState::checking : OptionState::answered;
  }
  const bool unreadable =
      places->fault and std::holds_alternative<io::Error>(*places->fault);
  const bool of_another =
      places->stations and *places->stations != ascii->found.header.stations;
  return unreadable or of_another ? OptionState::wrong : OptionState::answered;
}

[[nodiscard]] OptionState crs_state(const RunForm& form) {
  if (core::ascii::trim(form.run.crs).empty()) {
    return OptionState::missing;
  }
  if (not crs_of(form)) {
    return OptionState::wrong;
  }
  if (not question_of(form)) {
    return OptionState::answered;
  }
  const PlaceAnswer* const places = places_of(form);
  if (places == nullptr) {
    return OptionState::checking;
  }
  // The stations of a netCDF file are in the file itself, which was read.
  const bool wrong =
      places->fault and (std::holds_alternative<CrsFault>(*places->fault) or
                         netcdf_of(form) != nullptr);
  return wrong ? OptionState::wrong : OptionState::answered;
}

[[nodiscard]] OptionState start_state(const RunForm& form) {
  if (not own_start(form) and core::ascii::trim(form.run.start.date).empty()) {
    return OptionState::missing;
  }
  const io::AdcircSteps& steps = steps_of(form);
  const bool counted = steps.first and steps.last;
  return not start_of(form) or (counted and not cover_of(form))
             ? OptionState::wrong
             : OptionState::answered;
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

StartEntry start_entry(core::Time time) {
  const auto day = std::chrono::floor<std::chrono::days>(time);
  const std::string text = format_civil_time(
      {.date = day,
       .time_of_day = std::chrono::floor<std::chrono::minutes>(time - day)});
  // "Sep 5, 2004 00:00"
  const std::size_t gap = text.rfind(' ');
  return {.date = text.substr(0, gap), .time = text.substr(gap + 1)};
}

RunAnswers first_answers() {
  return {.crs = std::to_string(core::Epsg::wgs84().code()),
          .start = {.date = {}, .time = "00:00"}};
}

RunForm run_form(RunFile file, RunAnswers answers) {
  answers.start = first_answers().start;
  return {.file = std::move(file), .run = std::move(answers)};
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

bool holds_heights(const RunForm& form) {
  const AdcircKind kind = kind_of(form);
  return kind == AdcircKind::elevation or
         kind == AdcircKind::water_level_correction;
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
  const auto typed =
      parse_civil_time(form.run.start.date + ' ' + form.run.start.time);
  return typed.transform([](const WallTime& wall) {
    return core::Time{std::chrono::sys_days{wall.date} + wall.time_of_day};
  });
}

std::optional<core::Epsg> crs_of(const RunForm& form) {
  const std::string_view text = core::ascii::trim(form.run.crs);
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
                                 .axes = io::AxisOrder::as_written};
          },
          [&](const NetcdfRun& run) -> std::optional<PlaceQuestion> {
            return PlaceQuestion{
                .station_file = std::nullopt, .crs = *crs, .axes = run.axes};
          }},
      form.file);
}

const PlaceAnswer* places_of(const RunForm& form) {
  return form.places and question_of(form) == form.places->asked ? &*form.places
                                                                 : nullptr;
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

OptionState state_of(const RunForm& form, RunOption option) {
  if (is_refused(form, option)) {
    return OptionState::wrong;
  }
  switch (option) {
    case RunOption::station_file:
      return station_file_state(form);
    case RunOption::crs:
      return crs_state(form);
    case RunOption::datum:
      return kind_of(form) != AdcircKind::elevation or form.run.datum
                 ? OptionState::answered
                 : OptionState::missing;
    case RunOption::cold_start:
      break;
  }
  return start_state(form);
}

bool asks(const RunForm& form) {
  const PlaceAnswer* const places = places_of(form);
  return ascii_of(form) != nullptr or kind_of(form) == AdcircKind::elevation or
         (places != nullptr and not places->doubts.empty()) or
         not std::ranges::all_of(run_options, [&](RunOption option) {
           return state_of(form, option) == OptionState::answered;
         });
}

std::optional<RunOption> option_at_fault(const io::Error& error) {
  const auto* const format = std::get_if<io::FormatError>(&error);
  if (format == nullptr) {
    return std::nullopt;
  }
  const std::span errors{option_errors};
  const auto found =
      std::ranges::find(errors, format->code, &OptionError::code);
  return found != errors.end() ? std::optional{found->option} : std::nullopt;
}

RunForm with_answers_of(RunForm form, const RunAnswers& from) {
  form.run = from;
  form.refused.reset();
  return form;
}

}  // namespace mov::view
