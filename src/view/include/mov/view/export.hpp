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

#include "mov/core/geo.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/io/error.hpp"
#include "mov/io/series_table.hpp"
#include "mov/io/station_catalog.hpp"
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
/// hold: every rule of io's tables and writers that reads no sample has
/// passed. What can still fail is the disk. The plan shares the series it
/// chose; nothing after it goes back to the snapshot. An image has no tables:
/// its plan is the check, the file name and the members left out.
namespace mov::view {

// ---- What the user asks ----

/// The formats that hold data. io's series_json is the CLI's alone (Q15).
enum class DataFormat : std::uint8_t { csv, imeds, station_netcdf };
enum class ImageFormat : std::uint8_t { png, pdf };

/// Which series: those the chart shows, or every series of the station (in
/// compare, of every ready member, whatever the measure).
enum class SeriesChoice : std::uint8_t { shown, all };
/// Which samples: all that the chart spans, or those in its window.
enum class RangeChoice : std::uint8_t { whole, window };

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

/// A station as words name it.
struct NamedStation {
  core::StationKey id;
  /// Its source's, so it may be empty.
  core::StationText name;
  friend bool operator==(const NamedStation&, const NamedStation&) = default;
};

/// Where a station is, as core::FileStation has it.
struct StationPlace {
  core::Location location;
  std::optional<core::NativePoint> native;
  friend bool operator==(const StationPlace&, const StationPlace&) = default;
};

/// A station on its way into a file: its identity in the app, which decides
/// the file's name (file_stem), and what the file says of it. Made from one
/// source, so the two are of one station.
class ExportStation {
 public:
  /// A catalog's station.
  template <io::CatalogProvider P>
  explicit ExportStation(const core::GaugeStation<P>& station)
      : ref_{CatalogRef<P>{.id = station.id}},
        named_{.id = station.id.key(), .name = station.name},
        place_{
            StationPlace{.location = station.location, .native = std::nullopt}},
        source_{P::source} {}

  /// A station that its catalog does not hold (none is installed yet, or a
  /// refresh dropped it): an id, without a name or a place. It can still
  /// have series, as a favorite of USGS or NDBC does.
  template <io::CatalogProvider P>
  explicit ExportStation(const CatalogRef<P>& station)
      : ref_{station},
        named_{.id = station.id.key(), .name = {}},
        source_{P::source} {}

  /// A project station, as its file describes it, of the layer that the user
  /// calls `layer`.
  ExportStation(const ProjectStationRef& ref, core::FileStation station,
                core::StationText layer = {})
      : ref_{ref},
        layer_{std::move(layer)},
        named_{.id = std::move(station.id), .name = std::move(station.name)},
        place_{StationPlace{.location = station.location,
                            .native = station.native}},
        source_{station.source} {}

  [[nodiscard]] const StationRef& ref() const& noexcept { return ref_; }
  [[nodiscard]] const StationRef& ref() const&& = delete;
  [[nodiscard]] const NamedStation& named() const& noexcept { return named_; }
  [[nodiscard]] const NamedStation& named() const&& = delete;
  [[nodiscard]] const std::optional<StationPlace>& place() const& noexcept {
    return place_;
  }
  [[nodiscard]] const std::optional<StationPlace>& place() const&& = delete;
  [[nodiscard]] std::optional<core::DataSource> source() const noexcept {
    return source_;
  }
  /// Its layer's name; empty for a catalog's station.
  [[nodiscard]] const core::StationText& layer() const& noexcept {
    return layer_;
  }
  [[nodiscard]] const core::StationText& layer() const&& = delete;

  /// The same station under another id and name.
  [[nodiscard]] ExportStation called(NamedStation named) const {
    ExportStation other = *this;
    other.named_ = std::move(named);
    return other;
  }

  friend bool operator==(const ExportStation&, const ExportStation&) = default;

 private:
  StationRef ref_;
  core::StationText layer_;
  NamedStation named_;
  std::optional<StationPlace> place_;
  std::optional<core::DataSource> source_;
};

/// A series of the Details chart, the station it is of, and whether the user
/// shows it.
struct ChartedSeries {
  ExportStation station;
  /// Precondition of plan_export: not null.
  std::shared_ptr<const ShownSeries> series;
  bool shown;
};

/// The Details chart as it is when the snapshot is taken: again and again
/// while the export dialog is open, and at the press of Export. First come the
/// series of the station that is selected, then those of the runs and the gauge
/// it is compared with.
struct DetailsSnapshot {
  /// In the chart's order.
  std::vector<ChartedSeries> series;
  /// The visible window; nullopt for a chart that spans no time.
  std::optional<core::TimeRange> window;
};

/// The stations of `chart`, each once and in its order, as a file of it names
/// them. Where there are several, a layer's station has its layer's name behind
/// its own, "Shell Beach (Fine mesh)", since runs call their stations after the
/// gauges. So they have one id, too: a later one has its layer behind it,
/// "8761305_Fine mesh", and no two are alike.
[[nodiscard]] std::vector<ExportStation> stations_of(
    const DetailsSnapshot& chart);

/// What keeps a compare member from having series.
enum class NotReady : std::uint8_t {
  loading,
  failed,
  stalled,
  cancelled,
  /// Its query cannot be sent.
  not_offered,
  /// Its network's catalog has no menus for it.
  unlisted,
  /// A session has none, and the user has not asked for them.
  held_back,
};

/// None of the member's chosen series has a sample in the chosen range that
/// the format writes: any sample for CSV and station netCDF, whose all-Missing
/// series says that the gauge reported nothing; a value for IMEDS, which
/// writes no Missing and no Dry. Or the station answered that it has no data
/// there at all.
///
/// The rule is each series': one without such a sample is left out before
/// anything is checked, so it adds no rows and conflicts with nothing. A
/// member is left out when none of its series is left.
struct NoSamples {
  friend constexpr bool operator==(NoSamples, NoSamples) = default;
};

/// A member without series: not yet, or its station has none in the range.
struct WaitingMember {
  NamedStation station;
  std::variant<NotReady, NoSamples> why;
};
/// The measure is of the member's own series.
struct OwnSeries {
  friend constexpr bool operator==(OwnSeries, OwnSeries) = default;
};
/// A run's station at a member, and what it gives to draw. The run's series go
/// under the run's station, which computed them, and the difference under the
/// member's, which observed one side of it.
struct RunOfMember {
  ExportStation station;
  RunLines lines;
};
/// A member with its series, and what it gives under the measure:
/// OwnSeries just under a SeriesMeasure.
struct ReadyMember {
  ExportStation station;
  /// Precondition of plan_export: not null.
  std::shared_ptr<const DisplayedSeries> display;
  std::variant<OwnSeries, RunOfMember, SitsOut> gives{};
};

struct CompareMember {
  std::variant<WaitingMember, ReadyMember> state;
  /// Whether the user shows its line, whatever its state: a member can be
  /// hidden while it loads, or while it sits out of the measure.
  bool shown;
};

/// The compare chart, as DetailsSnapshot is the Details chart.
struct CompareSnapshot {
  Measure measure;
  /// By CompareSlot::index.
  std::array<std::optional<CompareMember>, CompareSlot::count> members;
  /// The time that the comparison covers. A project station's data are its
  /// whole file's, so they can reach years past the chart: RangeChoice::whole
  /// ends here too. nullopt when the members' data are all it covers.
  std::optional<core::TimeRange> span;
  /// The visible window; nullopt for a chart that spans no time.
  std::optional<core::TimeRange> window;
};

/// What an export is of. The scope is the alternative, so a request cannot
/// ask for one scope over the other's snapshot. Values and shared series: a
/// change of the selection or the set does not reach it.
using ExportSnapshot = std::variant<DetailsSnapshot, CompareSnapshot>;

// ---- Members left out ----

/// Observations are asked for and the member has only predictions
/// (is_stand_in), which an IMEDS file cannot mark as such station by station.
struct OnlyPredictions {
  friend constexpr bool operator==(OnlyPredictions, OnlyPredictions) = default;
};

/// The member's series is computed from two (FromComponents), and an IMEDS file
/// holds one series of a station.
struct OnlyComputed {
  friend constexpr bool operator==(OnlyComputed, OnlyComputed) = default;
};

using SkipReason =
    std::variant<NotReady, SitsOut, NoSamples, OnlyPredictions, OnlyComputed>;

/// A member that the request asks for and that gives nothing. With
/// SeriesChoice::shown a hidden member is not asked for, so it is not one.
struct SkippedMember {
  CompareSlot slot;
  NamedStation station;
  SkipReason why;
  friend bool operator==(const SkippedMember&, const SkippedMember&) = default;
};
/// A member that the file has.
struct NamedMember {
  CompareSlot slot;
  NamedStation station;
  friend bool operator==(const NamedMember&, const NamedMember&) = default;
};

/// Whose a changed series is: the file's one station's, whose name says
/// nothing; one's of several on the Details chart; or a compared station's.
struct OnlyStation {
  friend constexpr bool operator==(OnlyStation, OnlyStation) = default;
};
struct OneOfSeveral {
  friend constexpr bool operator==(OneOfSeveral, OneOfSeveral) = default;
};
using AlteredOf = std::variant<OnlyStation, OneOfSeveral, CompareSlot>;

/// A series that the file has otherwise than it was fetched or read, and what
/// the user did to it.
struct AlteredSeries {
  AlteredOf of;
  NamedStation station;
  /// What it is of ("Water level"), also where the chart says "Observed".
  std::string series;
  /// Not empty.
  SeriesNote note;
  friend bool operator==(const AlteredSeries&, const AlteredSeries&) = default;
};

/// Where a file differs from what the user may think it holds. The members are
/// a comparison's, each list by slot. For the dialog, the done toast (Q24) and
/// an image's own text.
struct MemberNotes {
  std::vector<SkippedMember> skipped;
  /// In the file with predictions where observations are asked for
  /// (is_stand_in).
  std::vector<NamedMember> stand_ins;
  /// An image's: in its legend, without a value in its window.
  std::vector<NamedMember> out_of_view;
  /// The names (series_label) of the series asked for that a data file does not
  /// have, as they are computed from its others (FromComponents);
  /// each once.
  std::vector<std::string> computed{};
  /// The series that are shifted, or of which the user stated what their file
  /// does not say, station by station.
  std::vector<AlteredSeries> altered{};

  [[nodiscard]] bool empty() const noexcept {
    return skipped.empty() and stand_ins.empty() and out_of_view.empty() and
           computed.empty() and altered.empty();
  }
  friend bool operator==(const MemberNotes&, const MemberNotes&) = default;
};

// ---- Why there is no plan ----

/// Why a request gives nothing; the first that holds.
enum class NothingReason : std::uint8_t {
  /// The compare set has no members, or the chart no series.
  nothing_there,
  /// Every series of the station is hidden.
  all_hidden,
  /// Every member is.
  members_hidden,
  /// The series shown are computed from others, and the format cannot have
  /// those in their place (OnlyComputed).
  only_computed,
  /// A member is not ready or sits out: NothingToExport::skipped says which.
  members_left_out,
  /// The members have predictions alone, and the format takes none for
  /// observations (OnlyPredictions).
  only_predictions,
  /// The window is asked for, as an image always does, and the chart has none.
  no_window,
  /// Nothing asked for has a sample in the range (NoSamples).
  no_samples,
};

/// Nothing to write, or for an image, which draws a series without samples
/// too, nothing to draw. In compare, with why each member gives none.
struct NothingToExport {
  NothingReason why;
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
/// The format writes each station's position, and this one has none
/// (ExportStation of a CatalogRef). CSV writes none, so it goes on.
struct NoPosition {
  core::StationKey station;
  friend bool operator==(const NoPosition&, const NoPosition&) = default;
};
/// An IMEDS block is one station's one series.
struct ImedsOneSeriesPerStation {
  core::StationKey station;
  friend bool operator==(const ImedsOneSeriesPerStation&,
                         const ImedsOneSeriesPerStation&) = default;
};
/// An IMEDS file names one quantity, in its header (io::write_imeds): `station`
/// has another than the first station.
struct ImedsOneQuantity {
  core::StationKey station;
  core::QuantityId found;
  core::StationKey first_station;
  core::QuantityId expected;
  friend bool operator==(const ImedsOneQuantity&,
                         const ImedsOneQuantity&) = default;
};
/// An IMEDS block has its station's name and not its id, and these two would
/// both be `name`, even with their ids in it (PlannedStation).
struct ImedsOneName {
  std::string name;
  core::StationKey first;
  core::StationKey second;
  friend bool operator==(const ImedsOneName&, const ImedsOneName&) = default;
};

/// Why a request has no plan, in the order of the checks: a request with two
/// problems reports the earlier alternative. The io conflicts are those of a
/// format of one table, and FormatError is what its writer would say. Their
/// words can depend on the format (an IMEDS file has one datum, a netCDF
/// variable has one), which is the caller's own request.
using ExportProblem =
    std::variant<NothingToExport, DuplicateStation, NoPosition,
                 io::DuplicateQuantity, ImedsOneSeriesPerStation,
                 ImedsOneQuantity, io::QuantityConflict, io::DatumConflict,
                 io::UnitConflict, ImedsOneName, io::FormatError>;

// ---- The plan ----

namespace detail {
struct ExportPlanner;
}  // namespace detail

/// A station of a planned table and its columns there: never empty, never
/// null, no quantity token twice, each with a sample to write (NoSamples).
///
/// The station is named as the file is to name it. IMEDS writes no id, so
/// there a station without a name is named by its id, and where two names
/// would read alike (io::imeds_name), as those of a model point named after
/// its gauge do, each is `<name>_<id>`; every station is, where one of those
/// is still another's name.
struct PlannedStation {
  NamedStation station;
  /// Engaged unless the format writes no position (CSV).
  std::optional<StationPlace> place;
  std::optional<core::DataSource> source;
  std::vector<std::shared_ptr<const ShownSeries>> series;
};
/// The stations of one table, never empty.
using PlannedTable = std::vector<PlannedStation>;

struct CsvPlan {
  /// Never empty.
  std::vector<PlannedTable> tables;
};
struct ImedsPlan {
  PlannedTable table;
};
struct StationNetcdfPlan {
  PlannedTable table;
  /// StationNetcdfTable::comment.
  std::optional<std::string> comment;
};

/// The tables of a data file, by its format, which can hold them. A
/// moved-from plan has none: only assign to it or destroy it.
class DataPlan {
 public:
  using Tables = std::variant<CsvPlan, ImedsPlan, StationNetcdfPlan>;

  [[nodiscard]] const Tables& tables() const& noexcept { return tables_; }
  [[nodiscard]] const Tables& tables() const&& = delete;
  /// Only the samples in it are written; nullopt for all.
  [[nodiscard]] const std::optional<core::TimeRange>& only() const noexcept {
    return only_;
  }

 private:
  friend struct detail::ExportPlanner;
  DataPlan(Tables tables, std::optional<core::TimeRange> only)
      : tables_{std::move(tables)}, only_{only} {}

  Tables tables_;
  std::optional<core::TimeRange> only_;
};

/// The picture of the chart, which `app` makes.
class ImagePlan {
 public:
  [[nodiscard]] ImageFormat format() const noexcept { return format_; }
  /// The chart's window: a chart without one has no time axis to draw.
  [[nodiscard]] core::TimeRange window() const noexcept { return window_; }

 private:
  friend struct detail::ExportPlanner;
  ImagePlan(ImageFormat format, core::TimeRange window) noexcept
      : format_{format}, window_{window} {}

  ImageFormat format_;
  core::TimeRange window_;
};

/// A request that can be carried out. Made only by plan_export.
class ExportPlan {
 public:
  using Task = std::variant<DataPlan, ImagePlan>;

  [[nodiscard]] const Task& task() const& noexcept { return task_; }
  [[nodiscard]] const Task& task() const&& = delete;

  /// Of a station only `computed` and `altered`.
  [[nodiscard]] const MemberNotes& notes() const& noexcept { return notes_; }
  [[nodiscard]] const MemberNotes& notes() const&& = delete;
  [[nodiscard]] MemberNotes notes() && noexcept { return std::move(notes_); }

  /// The file name to propose, `<stem>-<YYYYMMDD>-<YYYYMMDD>.<extension>`:
  /// file_stem of the station, of several the first with a series in it, or
  /// `compare-<n>-stations` with the number
  /// exported (`compare-1-station` for one), then `-predicted` or `-residual`
  /// when that is all the file has, then the UTC days of the first and last
  /// sample written (for an image, of its window). Without the days when there
  /// are none, or when a year is outside 0000-9999. Valid UTF-8 of at most 200
  /// bytes, and a legal name on Windows, macOS and Linux.
  [[nodiscard]] const std::string& file_name() const& noexcept {
    return file_name_;
  }
  [[nodiscard]] const std::string& file_name() const&& = delete;

 private:
  friend struct detail::ExportPlanner;
  ExportPlan(Task task, MemberNotes notes, std::string file_name)
      : task_{std::move(task)},
        notes_{std::move(notes)},
        file_name_{std::move(file_name)} {}

  Task task_;
  MemberNotes notes_;
  std::string file_name_;
};

/// The plan of `request` over what is shown, or the first problem in
/// ExportProblem's order. It reads metadata and times, never a sample, and
/// asks io's own rules (mov/io/series_table.hpp, csv_row_key, the writers'
/// schema checks): cheap enough to ask for every format while a dialog is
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

/// io::write_csv's tables, one after the other in one file. A CSV has no
/// positions: that of a station without one is 0, 0 here, and not written.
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
  /// What the user did to the series, for io::StationNcWriteOptions::comment:
  /// a line for each of MemberNotes::altered, "8761305 (Shell Beach), Water
  /// level: raised 0.12 m". None without one.
  std::optional<std::string> comment;
};
/// What to write, and by its type with which writer.
using PreparedExport = std::variant<CsvTables, ImedsTable, StationNetcdfTable>;

/// The plan's tables, with the samples in its range, in the units shown.
/// Copies the samples: run it on the pool. Total: plan_export has ruled out
/// every io::AssembleError. Precondition: `plan` is not moved from.
[[nodiscard]] PreparedExport prepare_export(const DataPlan& plan);

// ---- File names ----

/// The station's part of a file name: total, and legal on Windows, macOS and
/// Linux.
///
/// - A catalog station: `<provider token>-<id>` ("noaa_coops-8761724").
/// - A project station: `project-<name>`, then `-<id>` when the id is not the
///   name. Each run of characters that a file system refuses, a URL reads as
///   syntax or a reader cannot see (controls, bidirectional overrides, a
///   no-break space) is one `_`, both are cut at 64 bytes, between
///   characters, and lose spaces, dots and `_` at their ends. Where that
///   changed something, `-n<k>` follows, the station's number in its layer
///   from 1, so that "A/B" and "A:B" of one file stay two names. Two layers
///   can still give one name, and the save dialog asks before it overwrites.
[[nodiscard]] std::string file_stem(const ExportStation& station);

/// A layer as the user calls it, and the name of its file, which the layer has
/// until it is renamed.
struct NamedLayer {
  std::string_view name;
  std::string_view file;
};
/// Of a file in this format, without a dot: "csv", "pdf".
[[nodiscard]] std::string_view extension(DataFormat format);
[[nodiscard]] std::string_view extension(ImageFormat format);

/// The file name to propose for what is made of a layer,
/// `<what>-<its name>.<extension>`: "marks-ivan_marks.csv" of a layer
/// "ivan_marks.txt". The name loses the extension of the layer's file and is
/// made safe as file_stem does, so the whole is legal on Windows, macOS and
/// Linux; `<what>.<extension>` where nothing of it is left. Two layers can give
/// one name: the save dialog asks before it overwrites. Precondition: `what`
/// and `extension` are plain words.
[[nodiscard]] std::string layer_file_name(std::string_view what,
                                          const NamedLayer& layer,
                                          std::string_view extension);

}  // namespace mov::view
