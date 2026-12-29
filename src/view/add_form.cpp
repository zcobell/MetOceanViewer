// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/add_form.hpp"

#include <algorithm>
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
#include "mov/view/run_form.hpp"

namespace mov::view {

namespace {

[[nodiscard]] FormState state_of_run(const RunForm& form) {
  const auto any = [&](OptionState state) {
    return std::ranges::any_of(run_options, [&](RunOption option) {
      return state_of(form, option) == state;
    });
  };
  if (any(OptionState::wrong)) {
    return FormState::wrong;
  }
  return any(OptionState::missing) or any(OptionState::checking)
             ? FormState::open
             : FormState::complete;
}

[[nodiscard]] MarksPlan plan_of_marks(const MarksForm& form) {
  return {.unit = form.unit,
          .classes = form.unit == core::LengthUnit::foot
                         ? core::ErrorClasses::feet_default()
                         : core::ErrorClasses::meters_default()};
}

/// Whether the times of the file are ADCIRC's seconds. Another program may have
/// written them in another unit, with the date they count from: then the reader
/// takes both from the file.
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
      core::Overloaded{
          [&](const AsciiRun& run) -> std::optional<RunRead> {
            if (not run.station_file) {
              return std::nullopt;
            }
            return AsciiRead{
                .station_file = *run.station_file,
                .crs = *crs,
                .request = {.kind = kind,
                            .cold_start = *start,
                            .stations = stations,
                            .heights = io::HeightUnit::not_stated}};
          },
          [&](const NetcdfRun& run) -> std::optional<RunRead> {
            const PlaceAnswer* const places = places_of(form);
            if (places == nullptr) {
              return std::nullopt;
            }
            // What was looked at is what is read: the user saw where the
            // stations are, and is not told of it again as a warning.
            return io::AdcircNcRequest{
                .kind = kind,
                .cold_start = counts_seconds(run) ? start : std::nullopt,
                .crs = *crs,
                .stations = stations,
                .axes = places->exchanged ? io::AxisOrder::exchanged
                                          : io::AxisOrder::as_written};
          }},
      form.file);
}

[[nodiscard]] std::optional<core::ColumnStatement> heights_of(
    const RunForm& form) {
  core::ColumnStatement heights;
  if (const auto* const ascii = std::get_if<AsciiRun>(&form.file);
      ascii != nullptr and holds_heights(form)) {
    heights.unit = ascii->heights;
  }
  if (kind_of(form) == io::AdcircKind::elevation) {
    if (not form.run.datum) {
      return std::nullopt;
    }
    heights.datum = form.run.datum->stated;
  }
  return heights;
}

[[nodiscard]] std::optional<LayerPlan> plan_of_run(const RunForm& form) {
  auto read = read_of(form);
  const auto heights = heights_of(form);
  if (not read or not heights) {
    return std::nullopt;
  }
  return RunPlan{.read = *std::move(read), .heights = *heights};
}

}  // namespace

MarksForm marks_form(core::UnitSystem units) noexcept {
  return {.unit = units == core::UnitSystem::english ? core::LengthUnit::foot
                                                     : core::LengthUnit::meter};
}

FormState state_of(const AddForm& form) {
  return std::visit(
      core::Overloaded{[](const MarksForm&) { return FormState::complete; },
                       [](const RunForm& run) { return state_of_run(run); }},
      form);
}

bool reads_netcdf(const LayerPlan& plan) {
  return std::visit(
      core::Overloaded{
          [](const AsDetected& as) {
            return file_kind(as.kind).route == AddRoute::read_netcdf;
          },
          [](const MarksPlan&) { return false; },
          [](const RunPlan& run) {
            return std::holds_alternative<io::AdcircNcRequest>(run.read);
          }},
      plan);
}

core::SeriesSettings settings_of(const LayerPlan& plan,
                                 std::span<const core::SeriesMeta> schema) {
  const auto* const run = std::get_if<RunPlan>(&plan);
  if (run == nullptr) {
    return core::SeriesSettings::as_read(schema);
  }
  const auto stated = [&](const core::SeriesMeta& meta) {
    core::ColumnSettings column;
    if (core::fields_of(meta, column.stated).unit == core::FileSays::open) {
      column.stated.unit = run->heights.unit;
    }
    if (core::fields_of(meta, column.stated).datum == core::FileSays::open) {
      column.stated.datum = run->heights.datum;
    }
    return column;
  };
  return core::SeriesSettings::make(
             schema, {.columns = core::to_vector(
                          schema | std::views::transform(stated))})
      .value_or(core::SeriesSettings::as_read(schema));
}

std::optional<LayerPlan> plan_of(const AddForm& form) {
  if (state_of(form) != FormState::complete) {
    return std::nullopt;
  }
  return std::visit(
      core::Overloaded{[](const MarksForm& marks) -> std::optional<LayerPlan> {
                         return plan_of_marks(marks);
                       },
                       [](const RunForm& run) { return plan_of_run(run); }},
      form);
}

}  // namespace mov::view
