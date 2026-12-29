// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/series_settings.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/datum_shift.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"

namespace mov::view {

namespace {

/// Whether `unit` is one of length.
[[nodiscard]] const core::LengthUnit* length_unit(
    const std::optional<core::Unit>& unit) {
  return unit ? std::get_if<core::LengthUnit>(&*unit) : nullptr;
}

/// What the statement contradicts in what the file says of the column, if
/// anything.
[[nodiscard]] std::optional<SettingsFault> contradiction(
    const core::SeriesMeta& meta, const ColumnStatement& stated) {
  const ColumnFields fields = fields_of(meta, stated);
  if (stated.quantity and fields.quantity == FileSays::known) {
    return SettingsFault::quantity_known;
  }
  if (stated.unit and fields.unit == FileSays::known) {
    return SettingsFault::unit_known;
  }
  if (stated.datum and fields.datum == FileSays::known) {
    return SettingsFault::datum_known;
  }
  return std::nullopt;
}

/// Whether the statement leaves a datum on a unit that is no length ("kn above
/// MSL").
[[nodiscard]] bool datum_on_no_length(const ColumnStatement& stated,
                                      bool above_datum,
                                      const std::optional<core::Unit>& unit) {
  return (stated.unit or stated.datum) and above_datum and unit and
         length_unit(unit) == nullptr;
}

/// What does not go together once the statement is made, if anything. What the
/// file says itself is not held against the user.
[[nodiscard]] std::optional<SettingsFault> mismatch(
    const core::SeriesMeta& meta, const ColumnStatement& stated) {
  const core::QuantityId quantity = quantity_with(meta, stated);
  const std::optional<core::Unit>& unit =
      stated.unit ? stated.unit : meta.unit();
  const bool above_datum = stated.datum or meta.datum();
  const bool states_unit_or_quantity = stated.quantity or stated.unit;
  if (states_unit_or_quantity and unit and not unit_fits(quantity, *unit)) {
    return SettingsFault::unit_of_another_kind;
  }
  if (above_datum and not core::datum_applicable(quantity)) {
    return SettingsFault::no_datum_for_quantity;
  }
  if (datum_on_no_length(stated, above_datum, unit)) {
    return SettingsFault::datum_without_length;
  }
  if (stated.datum and not core::comparable_across_stations(*stated.datum)) {
    return SettingsFault::datum_of_one_station;
  }
  return std::nullopt;
}

/// Whether `by` is finite, in the unit of the heights too.
[[nodiscard]] bool finite_in(core::Length by, const core::SeriesMeta& heights) {
  const core::LengthUnit* const length = length_unit(heights.unit());
  return std::isfinite(by.as(core::LengthUnit::meter)) and length != nullptr and
         std::isfinite(by.as(*length));
}

[[nodiscard]] std::optional<SettingsFault> unfit(const Raise& raise,
                                                 const core::SeriesMeta& meta) {
  if (not is_height(meta)) {
    return SettingsFault::not_a_height;
  }
  return finite_in(raise.by, meta) ? std::nullopt
                                   : std::optional{SettingsFault::not_finite};
}

[[nodiscard]] std::optional<SettingsFault> unfit(const Rebase& rebase,
                                                 const core::SeriesMeta& meta) {
  const std::optional<core::VerticalDatum> datum = meta.datum();
  if (not is_height(meta)) {
    return SettingsFault::not_a_height;
  }
  if (not datum) {
    return SettingsFault::no_datum_to_leave;
  }
  if (rebase.from != *datum) {
    return SettingsFault::leaves_another_datum;
  }
  if (not core::comparable_across_stations(rebase.from)) {
    return SettingsFault::leaves_station_datum;
  }
  if (not core::comparable_across_stations(rebase.onto)) {
    return SettingsFault::datum_of_one_station;
  }
  if (rebase.onto == rebase.from) {
    return SettingsFault::same_datum;
  }
  return finite_in(rebase.by, meta) ? std::nullopt
                                    : std::optional{SettingsFault::not_finite};
}

[[nodiscard]] std::optional<SettingsFault> unfit(const PlainOffset& offset,
                                                 const core::SeriesMeta& meta) {
  if (is_height(meta)) {
    return SettingsFault::is_a_height;
  }
  if (offset.unit != meta.unit()) {
    return SettingsFault::offset_in_another_unit;
  }
  return std::isfinite(offset.by) ? std::nullopt
                                  : std::optional{SettingsFault::not_finite};
}

/// What is wrong with one column's settings by themselves, if anything.
[[nodiscard]] std::optional<SettingsFault> fault_of(
    const core::SeriesMeta& meta, const ColumnSettings& settings) {
  if (const auto fault = contradiction(meta, settings.stated)) {
    return fault;
  }
  if (const auto fault = mismatch(meta, settings.stated)) {
    return fault;
  }
  if (not settings.shift) {
    return std::nullopt;
  }
  // Why the shift cannot move the series, if it cannot.
  return std::visit([stated = stated_meta(meta, settings.stated)](
                        const auto& shift) { return unfit(shift, stated); },
                    *settings.shift);
}

/// Whether a shift moves nothing and says nothing: raised by 0.
[[nodiscard]] bool is_none(const ColumnShift& shift) {
  return std::visit(
      core::Overloaded{
          [](const Raise& raise) {
            return raise.by.as(core::LengthUnit::meter) == 0.0;
          },
          [](const Rebase&) { return false; },
          [](const PlainOffset& offset) { return offset.by == 0.0; }},
      shift);
}

/// Whether column `k`'s stated quantity is another column's too: a table has
/// each once.
[[nodiscard]] bool taken(std::span<const core::SeriesMeta> schema,
                         std::span<const ColumnSettings> columns,
                         std::size_t k) {
  if (not columns[k].stated.quantity) {
    return false;
  }
  const core::QuantityId quantity = quantity_with(schema[k], columns[k].stated);
  return std::ranges::any_of(
      std::views::iota(std::size_t{0}, schema.size()), [&](std::size_t other) {
        return other != k and
               quantity_with(schema[other], columns[other].stated) == quantity;
      });
}

/// What the shift adds, in the unit of `meta`, once stated.
[[nodiscard]] double offset_in(const ColumnShift& shift,
                               const core::SeriesMeta& meta) {
  const auto length = [&meta](core::Length by) {
    // A height has a unit of length (is_height).
    return by.as(std::get<core::LengthUnit>(*meta.unit()));
  };
  return std::visit(
      core::Overloaded{[&](const Raise& raise) { return length(raise.by); },
                       [&](const Rebase& rebase) { return length(rebase.by); },
                       [](const PlainOffset& offset) { return offset.by; }},
      shift);
}

/// `series` with what the user states.
[[nodiscard]] core::TimeSeries with_statement(core::TimeSeries series,
                                              const ColumnStatement& stated) {
  if (stated == ColumnStatement{}) {
    return series;
  }
  core::SeriesMeta meta = stated_meta(series.meta(), stated);
  core::TimeSeriesParts parts = std::move(series).into_parts();
  // The times and samples of a series make a series.
  return core::TimeSeries::make(std::move(parts.times),
                                std::move(parts.samples), std::move(meta))
      .value();
}

/// The full circle in the unit of `meta`, for a direction; nullopt for anything
/// else, and for a direction whose unit nobody says.
[[nodiscard]] std::optional<double> full_circle(const core::SeriesMeta& meta) {
  if (not core::is_direction(meta.quantity()) or not meta.unit()) {
    return std::nullopt;
  }
  constexpr double degrees = 360.0;
  return core::conversion(core::degree(), *meta.unit())
      .transform(
          [](const core::Affine& to) { return std::optional{to(degrees)}; })
      .value_or(std::nullopt);
}

/// `value` moved by `by`, and back within `circle`, if there is one: [0, 360).
[[nodiscard]] double moved(double value, double by,
                           const std::optional<double>& circle) {
  const double sum = value + by;
  if (not circle) {
    return sum;
  }
  const double rest = std::fmod(sum, *circle);
  const double within = rest < 0.0 ? rest + *circle : rest;
  // A tiny negative rest and a full circle add up to the circle.
  return within < *circle ? within : 0.0;
}

[[nodiscard]] core::TimeSeries shifted(
    core::TimeSeries series, const std::optional<ColumnShift>& shift) {
  if (not shift) {
    return series;
  }
  if (const auto* const rebase = std::get_if<Rebase>(&*shift)) {
    // make refuses what core::rebase does.
    return core::rebase(std::move(series), rebase->by, rebase->onto).value();
  }
  const double by = offset_in(*shift, series.meta());
  const std::optional<double> circle = full_circle(series.meta());
  if (not circle) {
    // make refuses an offset that is not finite, so there is a calibration.
    const auto offset = core::Calibration::make({.scale = 1.0, .offset = by});
    return offset ? core::scale_offset(std::move(series), *offset) : series;
  }
  core::SeriesMeta meta = series.meta();
  core::TimeSeriesParts parts = std::move(series).into_parts();
  std::ranges::transform(
      parts.samples, parts.samples.begin(), [&](const core::Sample& sample) {
        const std::optional<double> value = sample.value();
        return value ? core::finite_or_missing(moved(*value, by, circle))
                     : sample;
      });
  return core::TimeSeries::make(std::move(parts.times),
                                std::move(parts.samples), std::move(meta))
      .value();
}

}  // namespace

bool is_of_shift(SettingsFault fault) noexcept {
  static constexpr std::array of_shift{SettingsFault::not_a_height,
                                       SettingsFault::is_a_height,
                                       SettingsFault::no_datum_to_leave,
                                       SettingsFault::leaves_another_datum,
                                       SettingsFault::leaves_station_datum,
                                       SettingsFault::same_datum,
                                       SettingsFault::offset_in_another_unit,
                                       SettingsFault::not_finite};
  return std::ranges::contains(of_shift, fault);
}

core::QuantityId quantity_with(const core::SeriesMeta& meta,
                               const ColumnStatement& stated) {
  return stated.quantity ? core::QuantityId{*stated.quantity} : meta.quantity();
}

ColumnFields fields_of(const core::SeriesMeta& meta,
                       const ColumnStatement& stated) {
  const auto known_or = [](bool known, FileSays otherwise) {
    return known ? FileSays::known : otherwise;
  };
  const bool unnamed =
      meta.quantity() == core::QuantityId{core::GenericQuantity::value()};
  const std::optional<core::Unit>& unit =
      meta.unit() ? meta.unit() : stated.unit;
  const bool has_datum = core::datum_applicable(quantity_with(meta, stated)) and
                         (not unit or length_unit(unit) != nullptr);
  return {
      .quantity = known_or(not unnamed, FileSays::open),
      .unit = known_or(meta.unit().has_value(), FileSays::open),
      .datum = known_or(meta.datum().has_value(),
                        has_datum ? FileSays::open : FileSays::not_applicable)};
}

ColumnStatement without_misfits(const core::SeriesMeta& meta,
                                ColumnStatement stated) {
  if (stated.unit and
      not unit_fits(quantity_with(meta, stated), *stated.unit)) {
    stated.unit.reset();
  }
  if (fields_of(meta, stated).datum != FileSays::open) {
    stated.datum.reset();
  }
  return stated;
}

bool is_height(const core::SeriesMeta& meta) {
  return core::datum_applicable(meta.quantity()) and
         length_unit(meta.unit()) != nullptr;
}

bool unit_fits(const core::QuantityId& quantity, const core::Unit& unit) {
  const auto* const registered = std::get_if<core::Quantity>(&quantity);
  const std::optional<core::Unit> canonical =
      registered != nullptr ? core::canonical_unit(*registered) : std::nullopt;
  return not canonical or core::conversion(unit, *canonical).has_value();
}

std::expected<SeriesSettings, SettingsError> SeriesSettings::make(
    std::span<const core::SeriesMeta> schema, Fields fields) {
  if (fields.columns.size() != schema.size()) {
    return std::unexpected{SettingsError{.fault = SettingsFault::column_count}};
  }
  // A loop: it ends at the first column at fault, and gives the fault.
  for (std::size_t k = 0; k < schema.size(); ++k) {
    std::optional<SettingsFault> fault = fault_of(schema[k], fields.columns[k]);
    if (not fault and taken(schema, fields.columns, k)) {
      fault = SettingsFault::quantity_taken;
    }
    if (fault) {
      return std::unexpected{
          SettingsError{.fault = *fault, .column = core::ColumnIndex{k}}};
    }
  }
  if (not core::in_file_range(core::Time{fields.later})) {
    return std::unexpected{
        SettingsError{.fault = SettingsFault::time_out_of_range}};
  }
  std::ranges::for_each(fields.columns, [](ColumnSettings& column) {
    if (column.shift and is_none(*column.shift)) {
      column.shift.reset();
    }
  });
  return SeriesSettings{std::move(fields)};
}

SeriesSettings SeriesSettings::as_read(
    std::span<const core::SeriesMeta> schema) {
  return SeriesSettings{
      Fields{.columns = std::vector<ColumnSettings>(schema.size())}};
}

core::SeriesMeta stated_meta(const core::SeriesMeta& meta,
                             const ColumnStatement& stated) {
  core::SeriesMeta out =
      core::SeriesMeta::make({.quantity = quantity_with(meta, stated),
                              .label = std::string{meta.label()},
                              .unit = stated.unit ? stated.unit : meta.unit()});
  if (const auto datum = stated.datum ? stated.datum : meta.datum()) {
    return out.assume_datum(*datum).value();
  }
  return out;
}

core::SeriesMeta adjusted_meta(const core::SeriesMeta& meta,
                               const ColumnSettings& settings) {
  core::SeriesMeta stated = stated_meta(meta, settings.stated);
  const auto* const rebase =
      settings.shift ? std::get_if<Rebase>(&*settings.shift) : nullptr;
  if (rebase == nullptr) {
    return stated;
  }
  return core::SeriesMeta::make({.quantity = stated.quantity(),
                                 .label = std::string{stated.label()},
                                 .unit = stated.unit()})
      .assume_datum(rebase->onto)
      .value();
}

std::vector<core::SeriesMeta> stated_schema(
    std::span<const core::SeriesMeta> schema, const SeriesSettings& settings) {
  std::vector<core::SeriesMeta> stated;
  stated.reserve(schema.size());
  std::ranges::transform(schema, settings.columns(), std::back_inserter(stated),
                         stated_meta, std::identity{}, &ColumnSettings::stated);
  return stated;
}

double adjusted_value(double value, const core::SeriesMeta& meta,
                      const ColumnSettings& settings) {
  if (not settings.shift) {
    return value;
  }
  const core::SeriesMeta stated = stated_meta(meta, settings.stated);
  return moved(value, offset_in(*settings.shift, stated), full_circle(stated));
}

std::expected<core::TimeSeries, core::TimeOverflow> adjusted(
    core::TimeSeries series, const SeriesSettings& settings,
    core::ColumnIndex k) {
  const ColumnSettings& column = settings.column(k);
  return core::shift_time(
      shifted(with_statement(std::move(series), column.stated), column.shift),
      settings.later());
}

ValueDigits adjusted_digits(ValueDigits as_read, const core::SeriesMeta& meta,
                            const ColumnSettings& settings) {
  if (not settings.shift) {
    return as_read;
  }
  const auto digits_in = [](core::Length by, core::LengthUnit entered,
                            core::LengthUnit shown) {
    return scaled(digits_of(by.as(entered)),
                  core::conversion(entered, shown).scale);
  };
  const auto of_length = [&](core::Length by) {
    const core::SeriesMeta stated = stated_meta(meta, settings.stated);
    // A height has a unit of length (is_height).
    const core::LengthUnit shown = std::get<core::LengthUnit>(*stated.unit());
    return std::ranges::min(
        digits_in(by, core::LengthUnit::meter, shown),
        digits_in(by, core::LengthUnit::foot, shown), {},
        [](ValueDigits d) { return std::pair{d.computed, d.decimals}; });
  };
  return finer(
      as_read,
      std::visit(
          core::Overloaded{
              [&](const Raise& raise) { return of_length(raise.by); },
              [&](const Rebase& rebase) { return of_length(rebase.by); },
              [](const PlainOffset& offset) { return digits_of(offset.by); }},
          *settings.shift));
}

}  // namespace mov::view
