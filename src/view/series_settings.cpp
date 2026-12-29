// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/series_settings.hpp"

#include <algorithm>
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

/// What the user says the series measures, else what the file says.
[[nodiscard]] core::QuantityId quantity_with(const core::SeriesMeta& meta,
                                             const ColumnStatement& stated) {
  return stated.quantity ? core::QuantityId{*stated.quantity} : meta.quantity();
}

/// What the statement contradicts in what the file says of the column, if
/// anything.
[[nodiscard]] std::optional<SettingsFault> contradiction(
    const core::SeriesMeta& meta, const ColumnStatement& stated) {
  if (stated.quantity and
      meta.quantity() != core::QuantityId{core::GenericQuantity::value()}) {
    return SettingsFault::quantity_known;
  }
  if (stated.unit and meta.unit()) {
    return SettingsFault::unit_known;
  }
  if (stated.datum and meta.datum()) {
    return SettingsFault::datum_known;
  }
  return std::nullopt;
}

/// What does not go together once the statement is made, if anything. What the
/// file says itself is not held against the user.
[[nodiscard]] std::optional<SettingsFault> mismatch(
    const core::SeriesMeta& meta, const ColumnStatement& stated) {
  const core::QuantityId quantity = quantity_with(meta, stated);
  const std::optional<core::Unit>& unit =
      stated.unit ? stated.unit : meta.unit();
  if ((stated.quantity or stated.unit) and unit and
      not unit_fits(quantity, *unit)) {
    return SettingsFault::unit_of_another_kind;
  }
  if ((stated.datum or meta.datum()) and not core::datum_applicable(quantity)) {
    return SettingsFault::no_datum_for_quantity;
  }
  if (stated.datum and not core::comparable_across_stations(*stated.datum)) {
    return SettingsFault::datum_of_one_station;
  }
  return std::nullopt;
}

/// Whether `by` is finite, in the unit of the heights too.
[[nodiscard]] bool finite_in(core::Length by, const core::SeriesMeta& heights) {
  const std::optional<core::Unit>& unit = heights.unit();
  const auto* const length =
      unit ? std::get_if<core::LengthUnit>(&*unit) : nullptr;
  return std::isfinite(by.as(core::LengthUnit::meter)) and length != nullptr and
         std::isfinite(by.as(*length));
}

/// Why `shift` cannot move the series of `meta`, if it cannot.
[[nodiscard]] std::optional<SettingsFault> unfit(const ColumnShift& shift,
                                                 const core::SeriesMeta& meta) {
  const bool height = is_height(meta);
  return std::visit(
      core::Overloaded{
          [&](const Raise& raise) -> std::optional<SettingsFault> {
            if (not height) {
              return SettingsFault::not_a_height;
            }
            return finite_in(raise.by, meta)
                       ? std::nullopt
                       : std::optional{SettingsFault::not_finite};
          },
          [&](const Rebase& rebase) -> std::optional<SettingsFault> {
            if (not height) {
              return SettingsFault::not_a_height;
            }
            if (not meta.datum()) {
              return SettingsFault::no_datum_to_leave;
            }
            if (not core::comparable_across_stations(rebase.onto)) {
              return SettingsFault::datum_of_one_station;
            }
            return finite_in(rebase.by, meta)
                       ? std::nullopt
                       : std::optional{SettingsFault::not_finite};
          },
          [&](const PlainOffset& offset) -> std::optional<SettingsFault> {
            if (height) {
              return SettingsFault::is_a_height;
            }
            return std::isfinite(offset.by)
                       ? std::nullopt
                       : std::optional{SettingsFault::not_finite};
          }},
      shift);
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
  return unfit(*settings.shift, stated_meta(meta, settings.stated));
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

[[nodiscard]] core::TimeSeries shifted(
    core::TimeSeries series, const std::optional<ColumnShift>& shift) {
  if (not shift) {
    return series;
  }
  if (const auto* const rebase = std::get_if<Rebase>(&*shift)) {
    // make refuses what core::rebase does.
    return core::rebase(std::move(series), rebase->by, rebase->onto).value();
  }
  const auto by = core::Calibration::make(
      {.scale = 1.0, .offset = offset_in(*shift, series.meta())});
  // make refuses an offset that is not finite.
  return by ? core::scale_offset(std::move(series), *by) : series;
}

}  // namespace

bool is_height(const core::SeriesMeta& meta) {
  return core::datum_applicable(meta.quantity()) and meta.unit() and
         std::holds_alternative<core::LengthUnit>(*meta.unit());
}

bool unit_fits(const core::QuantityId& quantity, const core::Unit& unit) {
  const auto* const registered = std::get_if<core::Quantity>(&quantity);
  const std::optional<core::Unit> canonical =
      registered != nullptr
          ? core::parse_unit(core::info(*registered).canonical_unit)
          : std::nullopt;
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
  const double scaled = settings.scale.affine()(value);
  return settings.shift ? scaled + offset_in(*settings.shift,
                                             stated_meta(meta, settings.stated))
                        : scaled;
}

std::expected<core::TimeSeries, core::TimeOverflow> adjusted(
    core::TimeSeries series, const SeriesSettings& settings,
    core::ColumnIndex k) {
  const ColumnSettings& column = settings.column(k);
  return core::shift_time(
      shifted(
          core::scale_offset(with_statement(std::move(series), column.stated),
                             column.scale),
          column.shift),
      settings.later());
}

}  // namespace mov::view
