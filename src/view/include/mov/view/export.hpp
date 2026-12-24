// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/io/export_format.hpp"
#include "mov/io/series_table.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

/// From what is shown to what is written (docs/chart-design.md section 6.4):
///
///   ExportRequest + ExportSnapshot      what the user asked, what is shown
///     -> plan_export                    on the GUI thread, metadata only
///     -> ExportPlan | ExportProblem     which series go into which table
///     -> prepare_export                 on the pool: the samples
///     -> PreparedExport                 the tables of the format's io writer
///
/// Only plan_export makes a plan, so a plan is an export the format can
/// hold. The plan shares the series it chose; nothing after it goes back to
/// the snapshot. An image has no tables: its plan is the check, the file name
/// and the members left out.
namespace mov::view {

// ---- What the user asks ----

/// The formats that hold data. io's series_json is the CLI's alone (Q15).
enum class DataFormat : std::uint8_t { csv, imeds, station_netcdf };
enum class ImageFormat : std::uint8_t { png, pdf };

[[nodiscard]] constexpr io::ExportFormat to_io(DataFormat format) noexcept {
  switch (format) {
    case DataFormat::csv:
      return io::ExportFormat::csv;
    case DataFormat::imeds:
      return io::ExportFormat::imeds;
    case DataFormat::station_netcdf:
      break;
  }
  return io::ExportFormat::station_netcdf;
}

/// Which series: those the chart shows, or every series of the station (in
/// compare, of every ready member, whatever the measure).
enum class SeriesChoice : std::uint8_t { shown, all };
/// Which samples: all that were fetched, or those in the chart's window.
enum class RangeChoice : std::uint8_t { fetched, window };

struct DataExport {
  DataFormat format;
  SeriesChoice series;
  RangeChoice range;
  friend constexpr bool operator==(DataExport, DataExport) = default;
};
/// The chart as it is shown.
struct ImageExport {
  ImageFormat format;
  friend constexpr bool operator==(ImageExport, ImageExport) = default;
};
using ExportRequest = std::variant<DataExport, ImageExport>;

// ---- What is shown ----

/// A station on its way into a file: its identity in the app, which decides
/// the file's name (file_stem), and what the file says of it.
struct ExportStation {
  StationRef ref;
  core::FileStation file;
  friend bool operator==(const ExportStation&, const ExportStation&) = default;
};

/// A series of the Details chart, and whether the user shows it.
struct ChartedSeries {
  /// Never null.
  std::shared_ptr<const ShownSeries> series;
  bool shown;
};

/// The Details chart at the press of Export.
struct StationSnapshot {
  ExportStation station;
  /// In the chart's order.
  std::vector<ChartedSeries> series;
  /// The visible window; nullopt for a chart that spans no time.
  std::optional<core::TimeRange> window;
};

/// What keeps a compare member from having series.
enum class NotReady : std::uint8_t {
  loading,
  failed,
  stalled,
  cancelled,
  /// Its query cannot be sent.
  not_offered,
  /// The CO-OPS catalog has no menus for it.
  unlisted,
};

/// A member with its series, and whether the user shows it.
struct ReadyMember {
  /// Never null.
  std::shared_ptr<const DisplayedSeries> display;
  bool shown;
};

struct CompareMember {
  ExportStation station;
  std::variant<NotReady, ReadyMember> state;
};

/// The compare chart at the press of Export.
struct CompareSnapshot {
  Measure measure;
  /// By CompareSlot::index.
  std::array<std::optional<CompareMember>, CompareSlot::count> members;
  std::optional<core::TimeRange> window;
};

/// What an export is of. The scope is the alternative, so a request cannot
/// ask for one scope over the other's snapshot. Values and shared series: a
/// change of the selection or the set does not reach it.
using ExportSnapshot = std::variant<StationSnapshot, CompareSnapshot>;

// ---- Members left out ----

/// None of the member's chosen series has a sample in the chosen range.
struct NoSamples {
  friend constexpr bool operator==(NoSamples, NoSamples) = default;
};
using SkipReason = std::variant<NotReady, SitsOut, NoSamples>;

/// A member the export leaves out though the user did not hide it.
struct SkippedMember {
  CompareSlot slot;
  core::FileStation station;
  SkipReason why;
  friend bool operator==(const SkippedMember&, const SkippedMember&) = default;
};

// ---- Why there is no plan ----

/// Every series is hidden, or has no sample in the chosen range (an image
/// needs only a shown series). In compare, why each member gives none.
struct NothingToExport {
  std::vector<SkippedMember> skipped;
  friend bool operator==(const NothingToExport&,
                         const NothingToExport&) = default;
};
/// Two members have one station id (a gauge, and the same gauge from a file),
/// and the file could not tell their rows apart.
struct DuplicateStation {
  core::StationKey station;
  CompareSlot first;
  CompareSlot second;
  friend bool operator==(const DuplicateStation&,
                         const DuplicateStation&) = default;
};
/// An IMEDS block is one station's one series.
struct ImedsOneSeriesPerStation {
  core::StationKey station;
  friend bool operator==(const ImedsOneSeriesPerStation&,
                         const ImedsOneSeriesPerStation&) = default;
};
/// An IMEDS file does not name its quantity, so it holds only one.
struct ImedsOneQuantity {
  core::QuantityId first;
  core::QuantityId other;
  friend bool operator==(const ImedsOneQuantity&,
                         const ImedsOneQuantity&) = default;
};
/// An IMEDS file names one datum, on its header line (Q29).
struct ImedsMixedDatums {
  io::DatumConflict conflict;
  friend bool operator==(const ImedsMixedDatums&,
                         const ImedsMixedDatums&) = default;
};
/// An IMEDS file names one unit, and these do not convert.
struct ImedsUnitConflict {
  io::UnitConflict conflict;
  friend bool operator==(const ImedsUnitConflict&,
                         const ImedsUnitConflict&) = default;
};
/// Two quantities would be one netCDF variable.
struct NetcdfQuantityConflict {
  io::QuantityConflict conflict;
  friend bool operator==(const NetcdfQuantityConflict&,
                         const NetcdfQuantityConflict&) = default;
};
/// A netCDF variable has one datum (Q23).
struct NetcdfMixedDatums {
  io::DatumConflict conflict;
  friend bool operator==(const NetcdfMixedDatums&,
                         const NetcdfMixedDatums&) = default;
};
/// A netCDF variable has one unit, and these do not convert.
struct NetcdfUnitConflict {
  io::UnitConflict conflict;
  friend bool operator==(const NetcdfUnitConflict&,
                         const NetcdfUnitConflict&) = default;
};

/// Why a request has no plan, in the order of the checks: a request with two
/// problems reports the earlier alternative.
using ExportProblem =
    std::variant<NothingToExport, DuplicateStation, io::DuplicateQuantity,
                 ImedsOneSeriesPerStation, ImedsOneQuantity, ImedsMixedDatums,
                 ImedsUnitConflict, NetcdfQuantityConflict, NetcdfMixedDatums,
                 NetcdfUnitConflict>;

// ---- The plan ----

namespace detail {
struct ExportPlanner;
}  // namespace detail

/// A station of a planned table and its columns there: never empty, never
/// null, no quantity token twice.
struct PlannedStation {
  core::FileStation station;
  std::vector<std::shared_ptr<const ShownSeries>> series;
};
/// The stations of one table, never empty.
using PlannedTable = std::vector<PlannedStation>;

/// The tables of a data file. Invariant: `format` can hold them, so there is
/// at least one, and exactly one unless it is CSV. A moved-from plan has
/// none: only assign to it or destroy it.
class DataPlan {
 public:
  [[nodiscard]] DataFormat format() const noexcept { return format_; }
  [[nodiscard]] std::span<const PlannedTable> tables() const& noexcept {
    return tables_;
  }
  std::span<const PlannedTable> tables() const&& = delete;
  /// Only the samples in it are written; nullopt for all.
  [[nodiscard]] const std::optional<core::TimeRange>& only() const noexcept {
    return only_;
  }

 private:
  friend struct detail::ExportPlanner;
  DataPlan(DataFormat format, std::vector<PlannedTable> tables,
           std::optional<core::TimeRange> only)
      : format_{format}, tables_{std::move(tables)}, only_{only} {}

  DataFormat format_;
  std::vector<PlannedTable> tables_;
  std::optional<core::TimeRange> only_;
};

/// The picture of the chart, which `app` makes.
class ImagePlan {
 public:
  [[nodiscard]] ImageFormat format() const noexcept { return format_; }

 private:
  friend struct detail::ExportPlanner;
  explicit ImagePlan(ImageFormat format) noexcept : format_{format} {}

  ImageFormat format_;
};

/// A request that can be carried out. Made only by plan_export.
class ExportPlan {
 public:
  using Task = std::variant<DataPlan, ImagePlan>;

  [[nodiscard]] const Task& task() const& noexcept { return task_; }
  const Task& task() const&& = delete;

  /// The compare members it leaves out, by slot; none for a station. For the
  /// done toast (Q24).
  [[nodiscard]] std::span<const SkippedMember> skipped() const& noexcept {
    return skipped_;
  }
  std::span<const SkippedMember> skipped() const&& = delete;

  /// The file name to propose, `<stem>-<YYYYMMDD>-<YYYYMMDD>.<extension>`:
  /// file_stem of the station, or `compare-<n>-stations` with the number
  /// exported, then the UTC days of the first and last sample written (for
  /// an image, of its window). Without the days when there are none, or when
  /// a year is outside 0000-9999. Valid UTF-8 of at most 200 bytes, and a
  /// legal name on Windows, macOS and Linux.
  [[nodiscard]] const std::string& file_name() const& noexcept {
    return file_name_;
  }
  const std::string& file_name() const&& = delete;

 private:
  friend struct detail::ExportPlanner;
  ExportPlan(Task task, std::vector<SkippedMember> skipped,
             std::string file_name)
      : task_{std::move(task)},
        skipped_{std::move(skipped)},
        file_name_{std::move(file_name)} {}

  Task task_;
  std::vector<SkippedMember> skipped_;
  std::string file_name_;
};

/// The plan of `request` over what is shown, or the first problem in
/// ExportProblem's order. It reads metadata and the ends of the time axes,
/// never a sample: cheap enough to ask for every format while a dialog is
/// open (which is how it knows what to disable, and why).
///
/// - A station gives one table with a column per series, the CLI's shape.
/// - A compare set gives CSV one table per export column key (quantity, unit
///   and datum), in the order the keys are first met, member by member; so
///   every member's rows carry its own unit and datum (K17). IMEDS and
///   station netCDF hold one table, so mixed keys are a problem or, for units
///   that convert, take the first station's (io::assemble).
[[nodiscard]] std::expected<ExportPlan, ExportProblem> plan_export(
    const ExportRequest& request, const ExportSnapshot& snapshot);

// ---- The tables ----

/// io::write_csv's tables, one after the other in one file.
struct CsvTables {
  std::vector<core::StationTable> tables;
};
/// io::write_imeds' table: one column.
struct ImedsTable {
  core::StationTable table;
};
/// io::write_station_netcdf's table.
struct StationNetcdfTable {
  core::StationTable table;
};
/// What to write, and by its type with which writer.
using PreparedExport = std::variant<CsvTables, ImedsTable, StationNetcdfTable>;

/// The plan's tables, with the samples in its range, in the units shown.
/// Copies the samples: run it on the pool.
///
/// plan_export has ruled out every AssembleError but one: a sample's time
/// beyond +-core::max_abs_time_ms (core::TimeOutOfRange), which no file
/// holds.
[[nodiscard]] std::expected<PreparedExport, io::AssembleError> prepare_export(
    const DataPlan& plan);

// ---- File names ----

/// The station's part of a file name, and of a PDF's title: total, and legal
/// as a name on Windows, macOS and Linux.
///
/// - A catalog station: `<provider token>-<id>` ("noaa_coops-8761724").
/// - A project station: `project-<name>`, then `-<id>` when the id is not the
///   name. Each run of characters that a file system refuses, a URL reads as
///   syntax or a reader cannot see (controls, bidirectional overrides) is one
///   `_`, both are cut at 64 bytes, between characters, and lose spaces, dots
///   and `_` at their ends. Where that changed something, `-<n>` follows, the
///   station's number in its layer, so that "A/B" and "A:B" stay two names.
[[nodiscard]] std::string file_stem(const ExportStation& station);

}  // namespace mov::view
