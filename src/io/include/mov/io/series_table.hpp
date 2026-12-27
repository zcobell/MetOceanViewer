// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Stations' series as the one table the export writers take: assemble()
// and the unit conversion before it (in_system). The CLI's `fetch` and the
// app's export share them; the errors are values, worded at each edge.

#pragma once

#include <expected>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/io/daily_at_station.hpp"

namespace mov::io {

/// A table of instants and the sensor of its columns that are not their
/// site's main one (USGS sublocations, written by the JSON writer).
struct InstantSeries {
  core::StationTable table;
  std::vector<ColumnSublocation> sublocations{};
};

/// One station's columns as a fetch delivered them, for assemble().
struct StationColumns {
  core::FileStation station;
  std::vector<core::TimeSeries> columns;
  /// The sensor every column measures when it is not the site's main one.
  std::optional<core::usgs::Sublocation> sublocation{};
};

/// A station with two columns of one quantity token: a table has one
/// column per quantity at each station.
struct DuplicateQuantity {
  core::StationKey station;
  core::QuantityId quantity;
  friend bool operator==(const DuplicateQuantity&,
                         const DuplicateQuantity&) = default;
};

/// A later station's (`station`) series has the token of an earlier
/// station's (`first_station`, the first it disagrees with) but is another
/// quantity: two generic quantities that differ in standard name
/// (core::GenericQuantity), or that both have a label and differ in it, which
/// is all that says what a generic quantity is; a label that only repeats the
/// token counts as none. A schema keys on the token, so the table would label
/// one as the other.
struct QuantityConflict {
  core::StationKey station;
  std::string token;
  core::StationKey first_station;
  friend bool operator==(const QuantityConflict&,
                         const QuantityConflict&) = default;
};

/// A quantity whose series at a later station (`station`, against `found`)
/// is against another datum than at the first station that has it
/// (`first_station`, against `expected`); nullopt is no datum. A table's
/// variable carries one datum, so the later station would be labelled with
/// the first one's.
struct DatumConflict {
  core::StationKey station;
  core::QuantityId quantity;
  std::optional<core::VerticalDatum> found;
  core::StationKey first_station;
  std::optional<core::VerticalDatum> expected;
  friend bool operator==(const DatumConflict&, const DatumConflict&) = default;
};

/// A quantity whose series at a later station (`station`, in `found`) is in
/// a unit that does not convert to its unit at the first station that has
/// it (`first_station`, `expected`); nullopt is no unit, which converts to
/// nothing but no unit.
struct UnitConflict {
  core::StationKey station;
  core::QuantityId quantity;
  std::optional<core::Unit> found;
  core::StationKey first_station;
  std::optional<core::Unit> expected;
  friend bool operator==(const UnitConflict&, const UnitConflict&) = default;
};

/// Why the stations do not make one table. TableError is what
/// core::StationTable::make refuses besides: two stations with one id, a
/// time beyond the file bound. A schema that repeats a token cannot reach
/// it (QuantityConflict, DuplicateQuantity).
using AssembleError =
    std::variant<core::TableError, DuplicateQuantity, QuantityConflict,
                 DatumConflict, UnitConflict>;

// ---- The rules of a table ----
//
// Metadata only. assemble() asks them column by column;
// view::plan_export (mov/view/export.hpp), which must say why a format cannot
// hold a set before a sample is copied, asks them rule by rule.

/// A series that goes into a table, by what the rules read. It does not own:
/// `station` and `meta`, never null, must outlive it.
struct TableColumn {
  const core::StationKey* station;
  const core::SeriesMeta* meta;
};

/// Why `later` cannot join the `earlier` columns of its own station.
[[nodiscard]] std::optional<DuplicateQuantity> duplicate_quantity(
    std::span<const TableColumn> earlier, const TableColumn& later);

/// The columns a table has so far, as the three rules below read them: of
/// every token the first column, and the first whose label says what a generic
/// quantity is. A rule gives the same answer as over all the columns added, at
/// a cost that does not grow with the stations.
class TableRepresentatives {
 public:
  TableRepresentatives() = default;
  /// Of `columns`, each added in order. Implicit while view::plan_export asks
  /// the rules over a span of its own.
  // NOLINTNEXTLINE(google-explicit-constructor,hicpp-explicit-conversions)
  TableRepresentatives(std::span<const TableColumn> columns);

  /// Adds a column that the rules let join the table, if they need it.
  void add(const TableColumn& accepted);

  [[nodiscard]] std::span<const TableColumn> columns() const& noexcept {
    return columns_;
  }
  std::span<const TableColumn> columns() && = delete;

 private:
  std::vector<TableColumn> columns_;
};

/// Why `later` cannot join the `earlier` columns of its table, by one rule.
/// The datum and the unit are held against the first column of its token.
[[nodiscard]] std::optional<QuantityConflict> quantity_conflict(
    const TableRepresentatives& earlier, const TableColumn& later);
[[nodiscard]] std::optional<DatumConflict> datum_conflict(
    const TableRepresentatives& earlier, const TableColumn& later);
[[nodiscard]] std::optional<UnitConflict> unit_conflict(
    const TableRepresentatives& earlier, const TableColumn& later);

/// The metadata of the table's variables: one for every quantity token, in
/// the order first met, that of its first series. The label is kept only when
/// every series of the token has it: a writer names every station's data with
/// it, and without one it uses the registry's name, or the token.
[[nodiscard]] std::vector<core::SeriesMeta> table_schema(
    std::span<const TableColumn> columns);

/// The stations as one table: the schema is table_schema's, over the
/// stations' columns (station by station, column by column); a later series of
/// a quantity is converted to that unit (io::to_unit_of) when its unit differs.
/// Each station's axis is the union of its columns' times, and a column is
/// Missing where it has no sample; a station without a quantity has it all
/// Missing.
///
/// A later series' quantity and datum must equal the first one's: a variable
/// has one datum, and the writers label every station's column with it. STND
/// names each station's own zero, so one STND variable is true of every
/// station; whether two stations' STND heights may share a chart axis is the
/// view's rule, not the table's.
///
/// The checks run station by station, column by column: DuplicateQuantity,
/// QuantityConflict, DatumConflict, then UnitConflict; the first failing
/// column is the error. TableError is checked last, over the whole table.
[[nodiscard]] std::expected<InstantSeries, AssembleError> assemble(
    std::vector<StationColumns> stations);

/// A series in_system could not convert: its station, its quantity, and
/// why (StatisticNotConvertible only for daily values).
struct UnitRefused {
  core::StationKey station;
  core::QuantityId quantity;
  core::DailyUnitError reason;
  friend bool operator==(const UnitRefused&, const UnitRefused&) = default;
};

/// Every series in the unit `system` gives it (core::convert), before
/// assemble; a series in that unit already is kept as it is. The error is
/// every series that cannot be converted, in station and column order.
[[nodiscard]] std::expected<std::vector<StationColumns>,
                            std::vector<UnitRefused>>
in_system(std::vector<StationColumns> stations, core::UnitSystem system);
[[nodiscard]] std::expected<std::vector<DailyAtStation>,
                            std::vector<UnitRefused>>
in_system(std::vector<DailyAtStation> stations, core::UnitSystem system);

}  // namespace mov::io
