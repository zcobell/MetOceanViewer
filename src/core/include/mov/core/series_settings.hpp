// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"

/// What the user says of the series of a file, and how they are moved
/// (docs/phase6-design.md section 2.2). The file and its table stay as they
/// are: `adjusted` applies the settings to a series that is taken from it.
namespace mov::core {

/// What the user states where the file does not: each is set only for what the
/// file leaves out.
struct ColumnStatement {
  /// For a series the file calls only `value`.
  std::optional<Quantity> quantity{};
  std::optional<Unit> unit{};
  std::optional<VerticalDatum> datum{};
  friend bool operator==(const ColumnStatement&,
                         const ColumnStatement&) = default;
};

/// Every height moves by `by`; the datum stays.
struct Raise {
  Length by;
  friend constexpr bool operator==(const Raise&, const Raise&) = default;
};
/// The heights are put on another datum: `by` is the height of `from`, the one
/// they are on, above `onto` (core::rebase). It is of these two only, so
/// heights that turn out to be on another than `from` do not take it.
struct Rebase {
  VerticalDatum from;
  Length by;
  VerticalDatum onto;
  friend constexpr bool operator==(const Rebase&, const Rebase&) = default;
};
/// A series that is no height moves by `by` in `unit`, which is its own; none
/// for a series whose unit nobody says. So 5 kn never become 5 m/s when the
/// unit is stated anew. A direction in degrees stays in [0, 360).
struct PlainOffset {
  double by;
  std::optional<Unit> unit{};
  friend bool operator==(const PlainOffset&, const PlainOffset&) = default;
};
using ColumnShift = std::variant<Raise, Rebase, PlainOffset>;

/// The settings of one of a layer's columns.
struct ColumnSettings {
  ColumnStatement stated{};
  /// Every value is multiplied by it, before the shift. The unit stays, so it
  /// is no conversion: heights of 2 m with 1.05 are 2.1 m.
  std::optional<double> scale{};
  std::optional<ColumnShift> shift{};
  friend bool operator==(const ColumnSettings&,
                         const ColumnSettings&) = default;
};

/// Why settings do not fit the file.
enum class SettingsFault : std::uint8_t {
  /// Not one ColumnSettings for each of the file's columns.
  column_count,
  /// A statement of what the file says itself, and says otherwise.
  quantity_known,
  unit_known,
  datum_known,
  /// Another column has the quantity.
  quantity_taken,
  /// The unit does not measure the quantity: m/s for a water level.
  unit_of_another_kind,
  /// It leaves values above a datum in a unit that is no length: "kn above
  /// MSL".
  datum_without_length,
  /// The quantity has no vertical datum.
  no_datum_for_quantity,
  /// STND, each station's own zero (comparable_across_stations).
  datum_of_one_station,
  /// Raise or Rebase of what is no height.
  not_a_height,
  /// PlainOffset of a height, which is raised or rebased.
  is_a_height,
  /// Rebase of heights whose datum is not known.
  no_datum_to_leave,
  /// Rebase from another datum than the one the heights are on.
  leaves_another_datum,
  /// Rebase of heights on STND: one length cannot be right at every station.
  leaves_station_datum,
  /// Rebase onto the datum that the heights are on.
  same_datum,
  /// PlainOffset in another unit than the column's.
  offset_in_another_unit,
  /// An offset that is not finite, or is not in the column's unit; or a scale.
  not_finite,
  /// A scale of 0, which leaves nothing of the values.
  scale_is_zero,
  /// A scale of a direction: twice north-east is not south-east.
  scale_of_direction,
  /// A time shift beyond the times a file can hold.
  time_out_of_range,
};

/// A stable lower-case identifier, the same as the enumerator's name (for logs
/// and tests; user-facing text belongs to the app).
[[nodiscard]] std::string_view to_token(SettingsFault fault) noexcept;

/// The fault, and the column that has it; none for the time and for
/// column_count.
struct SettingsError {
  SettingsFault fault;
  std::optional<ColumnIndex> column{};
  friend bool operator==(const SettingsError&, const SettingsError&) = default;
};

/// Whether `fault` is of a shift, and not of what is stated. not_finite is one,
/// though a scale can have it too.
[[nodiscard]] bool is_of_shift(SettingsFault fault) noexcept;

/// What a file says of one thing of a series.
enum class FileSays : std::uint8_t {
  /// What it is, so it cannot be stated.
  known,
  /// Nothing: the user can state it.
  open,
  /// There is no such thing: a wind speed has no datum.
  not_applicable,
};
/// What can be stated of a column, once `stated` is: a quantity or a unit
/// decides whether there is a datum.
struct ColumnFields {
  FileSays quantity;
  FileSays unit;
  FileSays datum;
  friend bool operator==(const ColumnFields&, const ColumnFields&) = default;
};
[[nodiscard]] ColumnFields fields_of(const SeriesMeta& meta,
                                     const ColumnStatement& stated);

/// What the user says the series measures, else what the file says.
[[nodiscard]] QuantityId quantity_with(const SeriesMeta& meta,
                                       const ColumnStatement& stated);

/// `stated` without the unit and the datum that do not go with the rest of it:
/// what is left when the user states another quantity or unit.
[[nodiscard]] ColumnStatement without_misfits(const SeriesMeta& meta,
                                              ColumnStatement stated);

/// Whether the series are heights: they can have a datum and have a unit of
/// length. Only these are raised or put on another datum.
[[nodiscard]] bool is_height(const SeriesMeta& meta);

/// Whether a series of `quantity` may be in `unit`: a unit that converts to
/// the one the registry has for it. A generic quantity takes every unit.
[[nodiscard]] bool unit_fits(const QuantityId& quantity, const Unit& unit);

/// The settings of a layer's series, which fit the columns of its table
/// (`schema`): one ColumnSettings a column, and how much later every time is.
/// Only make and as_read build one, so no other settings can be applied.
class SeriesSettings {
 public:
  struct Fields {
    /// Every time moves by this much; earlier when negative.
    std::chrono::milliseconds later{};
    /// By the column's place in the schema.
    std::vector<ColumnSettings> columns{};
    friend bool operator==(const Fields&, const Fields&) = default;
  };

  /// `fields` if they fit `schema`; else the first fault, the columns in their
  /// order and the time last. A Raise or a PlainOffset by 0 is no shift and a
  /// scale of 1 none, so the settings have none; a Rebase by 0 is one. What is
  /// stated as the file says it is not kept either: a reader may have learned
  /// to read it since.
  [[nodiscard]] static std::expected<SeriesSettings, SettingsError> make(
      std::span<const SeriesMeta> schema, Fields fields);
  /// Those that leave every series as the file has it.
  [[nodiscard]] static SeriesSettings as_read(
      std::span<const SeriesMeta> schema);

  // Copied out of line, as view::AxisKey is: inlined, GCC 14 at -O3 reports a
  // column's unit as read uninitialized when a copy of the vector throws
  // (-Wmaybe-uninitialized, a false alarm).
  SeriesSettings(const SeriesSettings& other);
  SeriesSettings& operator=(const SeriesSettings& other);
  SeriesSettings(SeriesSettings&&) noexcept = default;
  SeriesSettings& operator=(SeriesSettings&&) noexcept = default;
  ~SeriesSettings() = default;

  [[nodiscard]] std::chrono::milliseconds later() const noexcept {
    return fields_.later;
  }
  [[nodiscard]] std::span<const ColumnSettings> columns() const& noexcept {
    return fields_.columns;
  }
  [[nodiscard]] std::span<const ColumnSettings> columns() const&& = delete;
  /// Precondition: the schema has a column `k`.
  [[nodiscard]] const ColumnSettings& column(ColumnIndex k) const& {
    return fields_.columns[k.value()];
  }
  [[nodiscard]] const ColumnSettings& column(ColumnIndex) const&& = delete;
  /// A copy of all of them, to change some and make settings again.
  [[nodiscard]] Fields fields() const&;
  [[nodiscard]] Fields fields() && noexcept { return std::move(fields_); }

  friend bool operator==(const SeriesSettings&,
                         const SeriesSettings&) = default;

 private:
  explicit SeriesSettings(Fields fields) noexcept
      : fields_{std::move(fields)} {}

  Fields fields_;
};

/// `meta` with what `stated` adds. Precondition: SeriesSettings::make took the
/// statement for this column.
[[nodiscard]] SeriesMeta stated_meta(const SeriesMeta& meta,
                                     const ColumnStatement& stated);
/// What the series are once adjusted: stated_meta, on the datum of a Rebase.
/// Precondition: as stated_meta.
[[nodiscard]] SeriesMeta adjusted_meta(const SeriesMeta& meta,
                                       const ColumnSettings& settings);

/// The columns of `schema` with what the user states of them. Precondition:
/// `settings` were made with it.
[[nodiscard]] std::vector<SeriesMeta> stated_schema(
    std::span<const SeriesMeta> schema, const SeriesSettings& settings);

/// `value`, one of the column's as the file has it, once adjusted.
/// Precondition: as adjusted_meta.
[[nodiscard]] double adjusted_value(double value, const SeriesMeta& meta,
                                    const ColumnSettings& settings);

/// `series`, column `k` of a station, with the settings: the statement, the
/// scale, the shift and the time, in this order. A value that overflows
/// becomes Missing. Fails only for a time beyond 64 bits, which no series of
/// a StationTable has. Precondition: `settings` were made with the
/// schema of its table. O(n): run it on the pool.
[[nodiscard]] std::expected<TimeSeries, TimeOverflow> adjusted(
    TimeSeries series, const SeriesSettings& settings, ColumnIndex k);

}  // namespace mov::core
