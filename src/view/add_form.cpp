// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/add_form.hpp"

#include <algorithm>
#include <expected>
#include <optional>
#include <ranges>
#include <span>
#include <variant>

#include "mov/core/hwm.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/cf_time.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/class_limits.hpp"
#include "mov/view/run_answers.hpp"
#include "mov/view/run_form.hpp"
#include "mov/view/settings.hpp"

namespace mov::view {

namespace {

[[nodiscard]] FormState state_of_run(const RunForm& form) {
  const auto any = [&](AnswerState state) {
    return std::ranges::any_of(run_questions, [&](RunQuestion question) {
      return state_of(form, question) == state;
    });
  };
  if (any(AnswerState::wrong)) {
    return FormState::wrong;
  }
  return any(AnswerState::missing) or any(AnswerState::checking)
             ? FormState::open
             : FormState::complete;
}

/// Whether the times of the file are ADCIRC's seconds. Its own date is then
/// given to the reader as the start, since the pane shows it, so that the
/// reader has nothing to warn of (`epoch_used`); the calendar was checked by
/// the outline. Another program may have written them in another unit, with the
/// date they count from: then the reader takes both from the file.
[[nodiscard]] bool counts_seconds(const NetcdfRun& run) {
  return not run.found.time_units or not run.found.time_units->parsed or
         run.found.time_units->parsed->unit == io::CfTimeUnit::second;
}

using RunRead = decltype(RunPlan::read);

/// None while an answer is missing, here and below.
[[nodiscard]] std::optional<RunRead> read_of(const RunForm& form) {
  const auto crs = crs_of(form);
  const auto start = start_of(form);
  if (not crs or not start) {
    return std::nullopt;
  }
  const io::AdcircKind kind = kind_of(form);
  const auto stations = core::StationSelection::all(station_count_of(form));
  return std::visit(
      core::Overloaded{[&](const AsciiRun& run) -> std::optional<RunRead> {
                         if (not run.station_file) {
                           return std::nullopt;
                         }
                         const auto units = units_of(form);
                         if (not units) {
                           return std::nullopt;
                         }
                         return AsciiRead{.station_file = *run.station_file,
                                          .crs = *crs,
                                          .axes = form.axes,
                                          .request = {.kind = kind,
                                                      .cold_start = *start,
                                                      .stations = stations,
                                                      .units = units->value}};
                       },
                       [&](const NetcdfRun& run) -> std::optional<RunRead> {
                         // The order of x and y is the reader's to find, with a
                         // warning where the file does not tell, unless the
                         // user said it.
                         return io::AdcircNcRequest{
                             .kind = kind,
                             .cold_start =
                                 counts_seconds(run) ? start : std::nullopt,
                             .crs = *crs,
                             .stations = stations,
                             .axes = form.axes};
                       }},
      form.file);
}

[[nodiscard]] std::optional<LayerPlan> plan_of_run(const RunForm& form) {
  auto read = read_of(form);
  if (not read) {
    return std::nullopt;
  }
  RunPlan plan{.read = *std::move(read), .later = later_of(form)};
  if (kind_of(form) == io::AdcircKind::elevation) {
    if (not form.run.datum) {
      return std::nullopt;
    }
    plan.datum = form.run.datum->value.stated;
  }
  return plan;
}

}  // namespace

HwmForm hwm_form(core::MarkUnit unit, const HwmClassDefaults& classes) {
  return {.limits = limits_of(classes.for_unit(unit), unit)};
}

HwmForm hwm_form(core::UnitSystem units, const HwmClassDefaults& classes) {
  return hwm_form(units == core::UnitSystem::english ? core::MarkUnit::foot
                                                     : core::MarkUnit::meter,
                  classes);
}

FormState state_of(const AddForm& form) {
  return std::visit(
      core::Overloaded{[](const HwmForm& marks) {
                         return classes_of(marks.limits) ? FormState::complete
                                                         : FormState::wrong;
                       },
                       [](const RunForm& run) { return state_of_run(run); }},
      form);
}

bool may_go_unseen(const AddForm& form) {
  return std::visit(
      core::Overloaded{[](const HwmForm&) { return false; },
                       [](const RunForm& run) { return may_go_unseen(run); }},
      form);
}

bool reads_netcdf(const LayerPlan& plan) {
  return std::visit(
      core::Overloaded{
          [](const AsDetected& as) {
            return file_kind(as.kind).route == AddRoute::read_netcdf;
          },
          [](const HwmPlan&) { return false; },
          [](const RunPlan& run) {
            return std::holds_alternative<io::AdcircNcRequest>(run.read);
          }},
      plan);
}

std::expected<core::SeriesSettings, core::SettingsError> settings_of(
    const LayerPlan& plan, std::span<const core::SeriesMeta> schema) {
  const auto* const run = std::get_if<RunPlan>(&plan);
  if (run == nullptr) {
    return core::SeriesSettings::as_read(schema);
  }
  const auto stated = [&](const core::SeriesMeta& meta) {
    core::ColumnSettings column;
    if (core::fields_of(meta, column.stated).datum == core::FileSays::open) {
      column.stated.datum = run->datum;
    }
    return column;
  };
  return core::SeriesSettings::make(
      schema,
      {.later = run->later,
       .columns = core::to_vector(schema | std::views::transform(stated))});
}

std::optional<LayerPlan> plan_of(const AddForm& form) {
  if (state_of(form) != FormState::complete) {
    return std::nullopt;
  }
  return std::visit(
      core::Overloaded{[](const HwmForm& marks) -> std::optional<LayerPlan> {
                         return HwmPlan{
                             .unit = marks.limits.unit,
                             .classes = classes_of(marks.limits).value()};
                       },
                       [](const RunForm& run) { return plan_of_run(run); }},
      form);
}

}  // namespace mov::view
