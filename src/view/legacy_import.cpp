// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/legacy_import.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/core/windows.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/legacy_session.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/layer_looks.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/run_answers.hpp"
#include "mov/view/run_form.hpp"

namespace mov::view {

namespace {

/// A factor of v4's menu.
struct MenuFactor {
  double factor;
  core::Unit from;
  core::Unit to;
};

/// The factors as v4 had them, which are not exact.
[[nodiscard]] const std::array<MenuFactor, 23>& menu_factors() {
  using enum core::LengthUnit;
  using enum core::SpeedUnit;
  using enum core::PressureUnit;
  static const std::array<MenuFactor, 23> factors{
      MenuFactor{.factor = 3.28084, .from = meter, .to = foot},
      MenuFactor{.factor = 0.3048, .from = foot, .to = meter},
      MenuFactor{.factor = 39.3701, .from = meter, .to = inch},
      MenuFactor{.factor = 12.0, .from = foot, .to = inch},
      MenuFactor{.factor = 1609.34, .from = statute_mile, .to = meter},
      MenuFactor{.factor = 5280.0, .from = statute_mile, .to = foot},
      MenuFactor{.factor = 0.621371, .from = kilometer, .to = statute_mile},
      MenuFactor{.factor = 1.60934, .from = statute_mile, .to = kilometer},
      MenuFactor{
          .factor = 2.23694, .from = meter_per_second, .to = mile_per_hour},
      MenuFactor{
          .factor = 0.44704, .from = mile_per_hour, .to = meter_per_second},
      MenuFactor{
          .factor = 1.46667, .from = mile_per_hour, .to = foot_per_second},
      MenuFactor{.factor = 1.94384, .from = meter_per_second, .to = knot},
      MenuFactor{.factor = 0.514444, .from = knot, .to = meter_per_second},
      MenuFactor{
          .factor = 3.28084, .from = meter_per_second, .to = foot_per_second},
      MenuFactor{
          .factor = 0.3048, .from = foot_per_second, .to = meter_per_second},
      MenuFactor{.factor = 0.592484, .from = foot_per_second, .to = knot},
      MenuFactor{.factor = 1.68781, .from = knot, .to = foot_per_second},
      MenuFactor{.factor = 98.07, .from = meter_of_water, .to = millibar},
      MenuFactor{.factor = 0.010197, .from = millibar, .to = meter_of_water},
      MenuFactor{.factor = 9806.38,
                 .from = meter_of_water,
                 .to = newton_per_square_meter},
      MenuFactor{.factor = 0.00010197442889221,
                 .from = newton_per_square_meter,
                 .to = meter_of_water},
      MenuFactor{
          .factor = 100.0, .from = millibar, .to = newton_per_square_meter},
      MenuFactor{
          .factor = 0.01, .from = newton_per_square_meter, .to = millibar}};
  return factors;
}

/// v4 stored six digits of a factor.
[[nodiscard]] bool is_stored_as(double factor, double stored) {
  constexpr double half_a_digit = 5e-6;
  return std::abs(stored - factor) <= half_a_digit * factor;
}

/// The same unit, whatever it is called: hPa and mbar.
[[nodiscard]] bool same_unit(const core::Unit& a, const core::Unit& b) {
  const auto to = core::conversion(a, b);
  return to and to->scale == 1.0 and to->offset == 0.0;
}

/// Whether `factor`, which is_stored_as says is none of the menu's, is so near
/// to one for `unit` that it may have been typed for it: 3.281 for 3.28084.
[[nodiscard]] std::optional<NearMenuFactor> near_menu_factor(
    double factor, const std::optional<core::Unit>& unit) {
  constexpr double near = 1e-3;
  const auto& factors = menu_factors();
  const auto found = std::ranges::find_if(factors, [&](const MenuFactor& menu) {
    return unit and same_unit(*unit, menu.from) and
           std::abs(factor - menu.factor) <= near * menu.factor;
  });
  return found == factors.end()
             ? std::nullopt
             : std::optional{NearMenuFactor{
                   .kept = factor, .from = found->from, .to = found->to}};
}

/// `calibration` of a series in `unit`: without its factor when that is one of
/// v4's menu for the unit, and then with the offset in `unit` too.
[[nodiscard]] core::Calibration without_menu_factor(
    const core::Calibration& calibration,
    const std::optional<core::Unit>& unit) {
  if (not unit) {
    return calibration;
  }
  const auto& factors = menu_factors();
  const auto found = std::ranges::find_if(factors, [&](const MenuFactor& menu) {
    return is_stored_as(menu.factor, calibration.scale()) and
           same_unit(*unit, menu.from);
  });
  if (found == factors.end()) {
    return calibration;
  }
  // The two of a row convert, and a finite offset stays one.
  return core::conversion(found->to, *unit)
      .transform([&](const core::Affine& back) {
        return core::Calibration::make(
                   {.scale = 1.0, .offset = back(calibration.offset())})
            .value_or(calibration);
      })
      .value_or(calibration);
}

/// The shift by `offset` of a series of `meta`, in its own unit.
[[nodiscard]] core::ColumnShift shift_by(double offset,
                                         const core::SeriesMeta& meta) {
  const std::optional<core::Unit>& unit = meta.unit();
  // A height has a unit of length.
  const auto* const length = unit and core::is_height(meta)
                                 ? std::get_if<core::LengthUnit>(&*unit)
                                 : nullptr;
  if (length != nullptr) {
    return core::Raise{.by = core::Length::in(offset, *length)};
  }
  return core::PlainOffset{.by = offset, .unit = unit};
}

/// Whether the row is of a run, as far as the session says.
[[nodiscard]] bool can_be_run(const std::optional<io::LegacyKindHint>& kind) {
  return not kind or kind->allows(io::FileType::adcirc_ascii) or
         kind->allows(io::FileType::adcirc_netcdf);
}

}  // namespace

ImportedRow import_row(io::LegacyRow row) {
  const auto start = row.cold_start.and_then(
      [&](core::Time time) -> std::optional<core::Time> {
        const bool chosen =
            time == std::chrono::floor<std::chrono::minutes>(time);
        return chosen and can_be_run(row.kind) ? std::optional{time}
                                               : std::nullopt;
      });
  RunSeed seed;
  if (row.crs) {
    seed.answers.crs.value = std::to_string(row.crs->code());
  }
  if (start) {
    seed.answers.start.value = start_entry(*start);
  }
  if (row.station_file) {
    if (const auto* const openable =
            std::get_if<io::OpenableFile>(&row.station_file->location)) {
      seed.station_file = openable->path;
    }
  }
  const std::chrono::milliseconds shift =
      row.time_shift.value_or(std::chrono::milliseconds{0});
  if (shift != std::chrono::milliseconds{0}) {
    seed.shift = shift;
  }
  return {.file = std::move(row.file),
          .station_file = std::move(row.station_file),
          .seed = std::move(seed),
          .looks = {.name = std::move(row.name),
                    .color = row.color.transform([](io::LegacyColor color) {
                      return LayerColor{OwnColor{.red = color.red,
                                                 .green = color.green,
                                                 .blue = color.blue}};
                    }),
                    .line = row.line_style.transform(line_style_of)
                                .value_or(LineStyle::solid),
                    .shown = row.shown},
          .drawn = {.calibration = row.calibration, .shift = shift},
          .claims = {.kind = row.kind, .start = start},
          .unusable = std::move(row.unusable)};
}

ImportedSeries imported_series(std::span<const core::SeriesMeta> schema,
                               const core::SeriesSettings& settings,
                               const LegacyDrawing& drawn, bool is_run) {
  const auto with = [&](core::SeriesSettings::Fields made) {
    return core::SeriesSettings::make(schema, std::move(made));
  };
  core::SeriesSettings::Fields shifted = settings.fields();
  if (not is_run) {
    // No reader gives a shift beyond the times of a file.
    shifted.later = drawn.shift;
  }
  const core::SeriesSettings later =
      with(std::move(shifted)).value_or(settings);
  const std::vector<core::SeriesMeta> stated =
      core::stated_schema(schema, settings);
  const core::Calibration all = drawn.calibration.value_or(core::Calibration{});
  const auto left_of = [&](const core::SeriesMeta& meta) {
    return without_menu_factor(all, meta.unit());
  };
  if (std::ranges::all_of(stated, [&](const core::SeriesMeta& meta) {
        return left_of(meta) == core::Calibration{};
      })) {
    return {.settings = later};
  }
  const core::Calibration left = left_of(stated.front());
  if (stated.size() > 1) {
    return {.settings = later, .lost = LostCalibration{.left = left}};
  }
  core::SeriesSettings::Fields fields = later.fields();
  fields.columns.front().scale = left.scale();
  fields.columns.front().shift = shift_by(left.offset(), stated.front());
  auto made = with(std::move(fields));
  if (not made) {
    return {.settings = later,
            .lost = LostCalibration{.left = left, .fault = made.error().fault}};
  }
  return {.settings = *std::move(made),
          .near_menu = near_menu_factor(left.scale(), stated.front().unit())};
}

core::TimeRange days_of(const io::LegacyDateRange& dates) {
  using std::chrono::days;
  using std::chrono::floor;
  // The last day is not before the first, so its end is after it.
  return core::TimeRange::make(floor<days>(dates.first),
                               floor<days>(dates.last) + days{1})
      .value();
}

}  // namespace mov::view
