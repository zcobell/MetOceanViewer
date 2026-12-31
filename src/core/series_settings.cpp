// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/series_settings.hpp"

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
#include <string_view>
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

namespace mov::core {

namespace {

/// Whether `unit` is one of length.
[[nodiscard]] const LengthUnit* length_unit(const std::optional<Unit>& unit) {
  return unit ? std::get_if<LengthUnit>(&*unit) : nullptr;
}

/// `stated` without what the file says of the column too.
[[nodiscard]] ColumnStatement without_repeats(const SeriesMeta& meta,
                                              ColumnStatement stated) {
  if (stated.quantity and QuantityId{*stated.quantity} == meta.quantity()) {
    stated.quantity.reset();
  }
  if (stated.unit == meta.unit()) {
    stated.unit.reset();
  }
  if (stated.datum == meta.datum()) {
    stated.datum.reset();
  }
  return stated;
}

/// What the statement contradicts in what the file says of the column, if
/// anything.
[[nodiscard]] std::optional<SettingsFault> contradiction(
    const SeriesMeta& meta, const ColumnStatement& stated) {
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
                                      const std::optional<Unit>& unit) {
  return (stated.unit or stated.datum) and above_datum and unit and
         length_unit(unit) == nullptr;
}

/// What does not go together once the statement is made, if anything. What the
/// file says itself is not held against the user.
[[nodiscard]] std::optional<SettingsFault> mismatch(
    const SeriesMeta& meta, const ColumnStatement& stated) {
  const QuantityId quantity = quantity_with(meta, stated);
  const std::optional<Unit>& unit = stated.unit ? stated.unit : meta.unit();
  const bool above_datum = stated.datum or meta.datum();
  const bool states_unit_or_quantity = stated.quantity or stated.unit;
  if (states_unit_or_quantity and unit and not unit_fits(quantity, *unit)) {
    return SettingsFault::unit_of_another_kind;
  }
  if (above_datum and not datum_applicable(quantity)) {
    return SettingsFault::no_datum_for_quantity;
  }
  if (datum_on_no_length(stated, above_datum, unit)) {
    return SettingsFault::datum_without_length;
  }
  if (stated.datum and not comparable_across_stations(*stated.datum)) {
    return SettingsFault::datum_of_one_station;
  }
  return std::nullopt;
}

/// Whether `by` is finite, in the unit of the heights too.
[[nodiscard]] bool finite_in(Length by, const SeriesMeta& heights) {
  const LengthUnit* const length = length_unit(heights.unit());
  return std::isfinite(by.as(LengthUnit::meter)) and length != nullptr and
         std::isfinite(by.as(*length));
}

[[nodiscard]] std::optional<SettingsFault> unfit(const Raise& raise,
                                                 const SeriesMeta& meta) {
  if (not is_height(meta)) {
    return SettingsFault::not_a_height;
  }
  return finite_in(raise.by, meta) ? std::nullopt
                                   : std::optional{SettingsFault::not_finite};
}

[[nodiscard]] std::optional<SettingsFault> unfit(const Rebase& rebase,
                                                 const SeriesMeta& meta) {
  const std::optional<VerticalDatum> datum = meta.datum();
  if (not is_height(meta)) {
    return SettingsFault::not_a_height;
  }
  if (not datum) {
    return SettingsFault::no_datum_to_leave;
  }
  if (rebase.from != *datum) {
    return SettingsFault::leaves_another_datum;
  }
  if (not comparable_across_stations(rebase.from)) {
    return SettingsFault::leaves_station_datum;
  }
  if (not comparable_across_stations(rebase.onto)) {
    return SettingsFault::datum_of_one_station;
  }
  if (rebase.onto == rebase.from) {
    return SettingsFault::same_datum;
  }
  return finite_in(rebase.by, meta) ? std::nullopt
                                    : std::optional{SettingsFault::not_finite};
}

[[nodiscard]] std::optional<SettingsFault> unfit(const PlainOffset& offset,
                                                 const SeriesMeta& meta) {
  if (is_height(meta)) {
    return SettingsFault::is_a_height;
  }
  if (offset.unit != meta.unit()) {
    return SettingsFault::offset_in_another_unit;
  }
  return std::isfinite(offset.by) ? std::nullopt
                                  : std::optional{SettingsFault::not_finite};
}

/// Why the values of `meta`, once stated, cannot be multiplied by `scale`.
[[nodiscard]] std::optional<SettingsFault> unfit(double scale,
                                                 const SeriesMeta& meta) {
  if (not std::isfinite(scale)) {
    return SettingsFault::not_finite;
  }
  if (scale == 0.0) {
    return SettingsFault::scale_is_zero;
  }
  return is_direction(meta.quantity())
             ? std::optional{SettingsFault::scale_of_direction}
             : std::nullopt;
}

/// What is wrong with one column's settings by themselves, if anything.
[[nodiscard]] std::optional<SettingsFault> fault_of(
    const SeriesMeta& meta, const ColumnSettings& settings) {
  if (const auto fault = contradiction(meta, settings.stated)) {
    return fault;
  }
  if (const auto fault = mismatch(meta, settings.stated)) {
    return fault;
  }
  const SeriesMeta stated = stated_meta(meta, settings.stated);
  if (const auto fault = settings.scale.and_then(
          [&](double scale) { return unfit(scale, stated); })) {
    return fault;
  }
  if (not settings.shift) {
    return std::nullopt;
  }
  // Why the shift cannot move the series, if it cannot.
  return std::visit([&](const auto& shift) { return unfit(shift, stated); },
                    *settings.shift);
}

/// Whether a shift moves nothing and says nothing: raised by 0.
[[nodiscard]] bool is_none(const ColumnShift& shift) {
  return std::visit(
      Overloaded{[](const Raise& raise) {
                   return raise.by.as(LengthUnit::meter) == 0.0;
                 },
                 [](const Rebase&) { return false; },
                 [](const PlainOffset& offset) { return offset.by == 0.0; }},
      shift);
}

/// Whether column `k`'s stated quantity is another column's too: a table has
/// each once.
[[nodiscard]] bool taken(std::span<const SeriesMeta> schema,
                         std::span<const ColumnSettings> columns,
                         std::size_t k) {
  if (not columns[k].stated.quantity) {
    return false;
  }
  const QuantityId quantity = quantity_with(schema[k], columns[k].stated);
  return std::ranges::any_of(
      std::views::iota(std::size_t{0}, schema.size()), [&](std::size_t other) {
        return other != k and
               quantity_with(schema[other], columns[other].stated) == quantity;
      });
}

/// What the shift adds, in the unit of `meta`, once stated.
[[nodiscard]] double offset_in(const ColumnShift& shift,
                               const SeriesMeta& meta) {
  const auto length = [&meta](Length by) {
    // A height has a unit of length (is_height).
    return by.as(std::get<LengthUnit>(*meta.unit()));
  };
  return std::visit(
      Overloaded{[&](const Raise& raise) { return length(raise.by); },
                 [&](const Rebase& rebase) { return length(rebase.by); },
                 [](const PlainOffset& offset) { return offset.by; }},
      shift);
}

/// `series` with what the user states.
[[nodiscard]] TimeSeries with_statement(TimeSeries series,
                                        const ColumnStatement& stated) {
  if (stated == ColumnStatement{}) {
    return series;
  }
  SeriesMeta meta = stated_meta(series.meta(), stated);
  TimeSeriesParts parts = std::move(series).into_parts();
  // The times and samples of a series make a series.
  return TimeSeries::make(std::move(parts.times), std::move(parts.samples),
                          std::move(meta))
      .value();
}

/// The full circle in the unit of `meta`, for a direction; nullopt for anything
/// else, and for a direction whose unit nobody says.
[[nodiscard]] std::optional<double> full_circle(const SeriesMeta& meta) {
  if (not is_direction(meta.quantity()) or not meta.unit()) {
    return std::nullopt;
  }
  constexpr double degrees = 360.0;
  return conversion(degree(), *meta.unit())
      .transform([](const Affine& to) { return std::optional{to(degrees)}; })
      .value_or(std::nullopt);
}

/// `value` moved by `by`, and back within `circle`, if there is one: [0, 360).
[[nodiscard]] double moved(double value, double by,
                           const std::optional<double>& circle) {
  const double sum = value + by;
  if (not circle or not std::isfinite(sum)) {
    return sum;
  }
  const double rest = std::fmod(sum, *circle);
  const double within = rest < 0.0 ? rest + *circle : rest;
  // A tiny negative rest and a full circle add up to the circle.
  return within < *circle ? within : 0.0;
}

[[nodiscard]] TimeSeries multiplied(TimeSeries series,
                                    const std::optional<double>& scale) {
  // make refuses a scale that is not finite, so there is a calibration.
  const auto by = scale.and_then([](double factor) {
    return Calibration::make({.scale = factor, .offset = 0.0});
  });
  return by ? scale_offset(std::move(series), *by) : series;
}

[[nodiscard]] TimeSeries shifted(TimeSeries series,
                                 const std::optional<ColumnShift>& shift) {
  if (not shift) {
    return series;
  }
  if (const auto* const rebase = std::get_if<Rebase>(&*shift)) {
    // make refuses what rebase does.
    return core::rebase(std::move(series), rebase->by, rebase->onto).value();
  }
  const double by = offset_in(*shift, series.meta());
  const std::optional<double> circle = full_circle(series.meta());
  if (not circle) {
    // make refuses an offset that is not finite, so there is a calibration.
    const auto offset = Calibration::make({.scale = 1.0, .offset = by});
    return offset ? scale_offset(std::move(series), *offset) : series;
  }
  SeriesMeta meta = series.meta();
  TimeSeriesParts parts = std::move(series).into_parts();
  std::ranges::transform(
      parts.samples, parts.samples.begin(), [&](const Sample& sample) {
        const std::optional<double> value = sample.value();
        return value ? finite_or_missing(moved(*value, by, circle)) : sample;
      });
  return TimeSeries::make(std::move(parts.times), std::move(parts.samples),
                          std::move(meta))
      .value();
}

}  // namespace

std::string_view to_token(SettingsFault fault) noexcept {
  static constexpr std::array<std::string_view, 20> tokens{
      "column_count",         "quantity_known",
      "unit_known",           "datum_known",
      "quantity_taken",       "unit_of_another_kind",
      "datum_without_length", "no_datum_for_quantity",
      "datum_of_one_station", "not_a_height",
      "is_a_height",          "no_datum_to_leave",
      "leaves_another_datum", "leaves_station_datum",
      "same_datum",           "offset_in_another_unit",
      "not_finite",           "scale_is_zero",
      "scale_of_direction",   "time_out_of_range",
  };
  static_assert(
      static_cast<std::size_t>(SettingsFault::time_out_of_range) + 1 ==
          tokens.size(),
      "a SettingsFault has no token");
  return tokens.at(static_cast<std::size_t>(fault));
}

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

QuantityId quantity_with(const SeriesMeta& meta,
                         const ColumnStatement& stated) {
  return stated.quantity ? QuantityId{*stated.quantity} : meta.quantity();
}

ColumnFields fields_of(const SeriesMeta& meta, const ColumnStatement& stated) {
  const auto known_or = [](bool known, FileSays otherwise) {
    return known ? FileSays::known : otherwise;
  };
  const bool unnamed = meta.quantity() == QuantityId{GenericQuantity::value()};
  const std::optional<Unit>& unit = meta.unit() ? meta.unit() : stated.unit;
  const bool has_datum = datum_applicable(quantity_with(meta, stated)) and
                         (not unit or length_unit(unit) != nullptr);
  return {
      .quantity = known_or(not unnamed, FileSays::open),
      .unit = known_or(meta.unit().has_value(), FileSays::open),
      .datum = known_or(meta.datum().has_value(),
                        has_datum ? FileSays::open : FileSays::not_applicable)};
}

ColumnStatement without_misfits(const SeriesMeta& meta,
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

bool is_height(const SeriesMeta& meta) {
  return datum_applicable(meta.quantity()) and
         length_unit(meta.unit()) != nullptr;
}

bool unit_fits(const QuantityId& quantity, const Unit& unit) {
  const auto* const registered = std::get_if<Quantity>(&quantity);
  const std::optional<Unit> canonical =
      registered != nullptr ? canonical_unit(*registered) : std::nullopt;
  return not canonical or conversion(unit, *canonical).has_value();
}

std::expected<SeriesSettings, SettingsError> SeriesSettings::make(
    std::span<const SeriesMeta> schema, Fields fields) {
  if (fields.columns.size() != schema.size()) {
    return std::unexpected{SettingsError{.fault = SettingsFault::column_count}};
  }
  std::ranges::transform(schema, fields.columns, fields.columns.begin(),
                         [](const SeriesMeta& meta, ColumnSettings column) {
                           column.stated =
                               without_repeats(meta, std::move(column.stated));
                           return column;
                         });
  // A loop: it ends at the first column at fault, and gives the fault.
  for (std::size_t k = 0; k < schema.size(); ++k) {
    std::optional<SettingsFault> fault = fault_of(schema[k], fields.columns[k]);
    if (not fault and taken(schema, fields.columns, k)) {
      fault = SettingsFault::quantity_taken;
    }
    if (fault) {
      return std::unexpected{
          SettingsError{.fault = *fault, .column = ColumnIndex{k}}};
    }
  }
  if (not in_file_range(Time{fields.later})) {
    return std::unexpected{
        SettingsError{.fault = SettingsFault::time_out_of_range}};
  }
  std::ranges::for_each(fields.columns, [](ColumnSettings& column) {
    if (column.shift and is_none(*column.shift)) {
      column.shift.reset();
    }
    if (column.scale == 1.0) {
      column.scale.reset();
    }
  });
  return SeriesSettings{std::move(fields)};
}

SeriesSettings::SeriesSettings(const SeriesSettings& other) = default;
SeriesSettings& SeriesSettings::operator=(const SeriesSettings& other) =
    default;

SeriesSettings::Fields SeriesSettings::fields() const& { return fields_; }

SeriesSettings SeriesSettings::as_read(std::span<const SeriesMeta> schema) {
  return SeriesSettings{
      Fields{.columns = std::vector<ColumnSettings>(schema.size())}};
}

SeriesMeta stated_meta(const SeriesMeta& meta, const ColumnStatement& stated) {
  SeriesMeta out =
      SeriesMeta::make({.quantity = quantity_with(meta, stated),
                        .label = std::string{meta.label()},
                        .unit = stated.unit ? stated.unit : meta.unit()});
  if (const auto datum = stated.datum ? stated.datum : meta.datum()) {
    return out.assume_datum(*datum).value();
  }
  return out;
}

SeriesMeta adjusted_meta(const SeriesMeta& meta,
                         const ColumnSettings& settings) {
  SeriesMeta stated = stated_meta(meta, settings.stated);
  const auto* const rebase =
      settings.shift ? std::get_if<Rebase>(&*settings.shift) : nullptr;
  if (rebase == nullptr) {
    return stated;
  }
  return SeriesMeta::make({.quantity = stated.quantity(),
                           .label = std::string{stated.label()},
                           .unit = stated.unit()})
      .assume_datum(rebase->onto)
      .value();
}

std::vector<SeriesMeta> stated_schema(std::span<const SeriesMeta> schema,
                                      const SeriesSettings& settings) {
  std::vector<SeriesMeta> stated;
  stated.reserve(schema.size());
  std::ranges::transform(schema, settings.columns(), std::back_inserter(stated),
                         stated_meta, std::identity{}, &ColumnSettings::stated);
  return stated;
}

double adjusted_value(double value, const SeriesMeta& meta,
                      const ColumnSettings& settings) {
  const double scaled = value * settings.scale.value_or(1.0);
  if (not settings.shift) {
    return scaled;
  }
  const SeriesMeta stated = stated_meta(meta, settings.stated);
  return moved(scaled, offset_in(*settings.shift, stated), full_circle(stated));
}

std::expected<TimeSeries, TimeOverflow> adjusted(TimeSeries series,
                                                 const SeriesSettings& settings,
                                                 ColumnIndex k) {
  const ColumnSettings& column = settings.column(k);
  return shift_time(
      shifted(multiplied(with_statement(std::move(series), column.stated),
                         column.scale),
              column.shift),
      settings.later());
}

}  // namespace mov::core
