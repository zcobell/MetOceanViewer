// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mov::io {

/// What a reader noticed and fixed or ignored while still producing a value.
/// A reader reports a problem it cannot continue past as an `Error` instead.
/// Each enumerator says what its Warning's `subject` holds; text taken from a
/// file is cut to ParseError::max_context_bytes on a UTF-8 boundary, and an
/// empty subject means the code says it all.
enum class WarningCode : std::uint8_t {
  // ---- series put in time order (core::normalize and its readers) ----------
  /// Descents in a series whose rows were sorted by time. Subject: the station
  /// (IMEDS), the time variable (foreign and legacy netCDF), or empty.
  times_reordered,
  /// Rows dropped because an earlier row had the same time; subject as above.
  /// The IMEDS writer: times that collide once floored to seconds.
  duplicate_times_dropped,
  /// Dropped rows whose values differed from the row kept; subject as above.
  conflicting_duplicate_times,

  // ---- values ---------------------------------------------------------------
  /// Exact legacy sentinels (-99999, -9999, -DBL_MAX) that became Missing.
  /// Subject: empty.
  legacy_sentinel_masked,
  /// NaN, Inf or a Fortran "****" that became Missing. Subject: where the
  /// first was (ADCIRC ASCII: "first at line <n>"; netCDF: the variable), or
  /// empty (IMEDS).
  nonfinite_masked,
  /// A unit outside the unit table that no registry quantity uses either; the
  /// unit is kept as text. Subject: the unit text as the file has it (not the
  /// spelling parse_unit made of it).
  unrecognized_unit,

  // ---- model text -----------------------------------------------------------
  /// A record cut short at the end of the file. Subject: "record <n>".
  partial_record_dropped,
  /// Fewer records than the header's NSnaps. Subject: "NSnaps <n>, read <m>".
  fewer_snapshots_than_header,
  /// More records than NSnaps (a restart appended to the file). Subject as
  /// above.
  more_snapshots_than_header,
  /// No cold start given: times are relative to the epoch of the time units.
  /// Subject: the units text (legacy station netCDF: the default
  /// referenceDate).
  epoch_used,
  /// Sub-millisecond digits of a time were rounded away. Subject: the time
  /// units text; empty from the IMEDS writer (times floored to seconds).
  time_precision_dropped,
  /// A header line of a high-water-mark file that is not a mark. Subject: the
  /// line, trimmed and cut.
  header_line_skipped,
  /// Station ids made unique with `#2`, `#3` suffixes. Subject: the id.
  duplicate_station_id_renamed,
  /// Station names or ids whose bytes were not UTF-8, replaced. Subject:
  /// empty; the count is the stations.
  invalid_utf8_replaced,

  // ---- station netCDF (docs/station-netcdf.md section 12.7) -----------------
  /// A CF file not written by v5. Subject: its `Conventions`.
  foreign_cf,
  /// No usable CRS: WGS 84 assumed. Subject: "EPSG:<n>" or the grid mapping
  /// variable that could not be used.
  crs_assumed,
  /// A projection used a ballpark or low-accuracy transformation. Subject:
  /// "EPSG:<n>".
  crs_approximate,
  /// A vertical datum text that is no datum core knows, or a datum on a
  /// quantity that cannot carry one: no datum. Subject: the text, or
  /// `<variable>:vertical_datum`.
  datum_unknown,
  /// A time zone other than UTC, read as UTC. Subject: the zone text.
  tz_assumed_utc,
  /// A variable that is not read. Subject: the variable, or
  /// `<variable>:<attribute>` when an attribute of it cannot be read.
  skipped_variable,
  /// A file of a newer minor version than this reader's. Subject: the version.
  minor_newer,
  /// A `station_provider` token core does not know: the station has no source.
  /// Subject: the token; the count is its stations.
  unknown_provider,
  /// A variable whose quantity could not be told: a generic one. Subject: the
  /// variable or its standard name.
  unknown_quantity,
  /// A legacy v4 station file. Subject: empty.
  legacy_dialect,

  // ---- line-oriented text formats (IMEDS) -----------------------------------
  /// A station's rows switched between 6 and 7 words. Subject: the station.
  row_shape_changed,
  /// A station block without rows. Subject: the station.
  empty_station,
  /// The value column's title names another unit than the header line that says
  /// the unit, which holds. Subject: the title's unit.
  header_units_disagree,
  /// Written values that a reader masks as a sentinel. Subject: the column
  /// token (station netCDF), or empty (IMEDS).
  value_reads_as_missing,
  /// The format has no id: only the name was written. Subject: empty.
  station_id_not_written,
  /// Missing and Dry samples the format cannot hold. Subject: empty.
  rows_omitted,

  // ---- netCDF model output --------------------------------------------------
  /// The CRS the caller gave is not the kind the file's `ics` says. Subject:
  /// "ics <n> but EPSG:<code> is <geographic|projected>".
  crs_mismatch,
  /// A given cold start is not the epoch of `time:units`. Subject: the units.
  cold_start_differs,
  /// Station coordinates over (time, station): step 0 was used. Subject: the
  /// x coordinate variable.
  coordinates_from_first_step,

  // ---- station netCDF writer: what is written differs from the table --------
  /// A column stored in its canonical unit. Subject: the column token.
  unit_converted,
  /// Stations with an empty name, written as "Station <id>". Subject: empty.
  station_name_substituted,
  /// Native points not kept: the file stores WGS 84 only (SN 10.1). Subject:
  /// empty.
  native_position_dropped,

  // ---- foreign and legacy station netCDF ------------------------------------
  /// A variable name that is no quantity token was given one. Subject: the
  /// variable's name.
  variable_renamed,
  /// Stations whose id was missing or empty in the file's id variable: the
  /// index (foreign) or the name (legacy) became the id. Subject: the id
  /// variable.
  station_id_substituted,
  /// A quality-flag variable of an unknown scheme. Subject: the flag variable.
  quality_flags_ignored,
  /// Samples a known quality scheme calls bad, made Missing. Subject: the data
  /// variable; the count is the samples.
  flagged_samples_masked,
  /// Samples flagged suspect, kept as they are. Subject as above; CO-OPS:
  /// `coops:f` (a record with a nonzero quality flag).
  suspect_samples_kept,

  // ---- provider responses (docs/providers-design.md section 4) --------------
  /// Records the provider marks as not yet quality-controlled, kept. Subject:
  /// where the mark is (CO-OPS `coops:q`, the records with `q` "p").
  provisional_samples,
  /// Sensors of a station list whose name the reader does not know: the
  /// station is kept without them. Subject: the name as found; the count is
  /// the sensors of that name.
  unknown_sensor,
  /// Stations of a station list that were left out, counted by reason.
  /// Subject: the reason (CO-OPS: `id`, `name`, `position`, `dates`,
  /// `sensors`, `member` for a member of the wrong JSON type, `type` for a
  /// tide-prediction type; the CO-OPS catalog merge: `no_active_sensor` for
  /// a station that offers nothing); the count is the stations.
  station_skipped,
  /// Samples the provider qualifies, kept. Subject: the qualifier as found
  /// (USGS: "ESTIMATED"); the count is the samples.
  qualified_samples,
  /// Rows of a series list (USGS combined-metadata) that were left out,
  /// counted by reason. Subject: the reason (`id`, `parameter`,
  /// `statistic`, `dates`, `member`, `station`, `name`, `position`); the
  /// count is the rows.
  series_skipped,
  /// Rows of a series list whose validity dates did not parse or were
  /// inverted: kept with an unknown validity. Subject: `dates`; the count is
  /// the rows.
  validity_ignored,

  // ---- station catalog (docs/station-catalog.md) ----------------------------
  /// Members and tokens of a newer minor version, ignored. Subject: where (a
  /// member path such as `stations[].coops.rain`, or a token as
  /// `stations[].coops.met[]=rain`, cut on a UTF-8 boundary; `other` past
  /// the 32nd distinct one); the count is how often.
  newer_content_ignored,
  /// Stations listed by several provider lists whose name or position
  /// differ: the first list's are kept. One warning: subject the smallest
  /// such station id, count the stations.
  station_lists_disagree,

  // ---- ADCIRC (docs/model-formats.md) ---------------------------------------
  /// `y` holds values that are no latitude: the longitudes of the stations, as
  /// serial runs of ADCIRC write them. Read the right way round. Subject:
  /// empty; the count is the stations of the file.
  station_axes_exchanged,
  /// `x` and `y` could both be either, and were read as exchanged because the
  /// stations then lie at the center of the run's projection and far from it
  /// otherwise. Subject and count as above.
  station_axes_judged_exchanged,
  /// Nothing in the file tells whether `x` and `y` are exchanged: read as
  /// written. Subject and count as above.
  station_axes_uncertain,
  /// The wind speeds are labeled in feet, which ADCIRC writes of a run with G
  /// in feet although they are in m s-1: read as m s-1. Subject: the label.
  wind_unit_ignored,
  /// Lines of a station file after the stations its count announces, which
  /// ADCIRC does not read either. Subject: empty; the count is the lines.
  extra_station_lines,

  // ---- sessions (docs/session-format.md) ------------------------------------
  /// A layer of a newer version's file that this one cannot show, left out with
  /// its data and all that refers to it. Subject: its name.
  session_layer_dropped,
  /// A layer whose settings do not fit its columns, left out in the same way.
  /// Subject: its name, the column's quantity and the core::SettingsFault, as
  /// in
  /// `Run 3: water_level: leaves_another_datum`.
  session_settings_unfit,
  /// A compared station that was left out: of a network this version does not
  /// know, of something it cannot ask, or of a layer that was left out.
  /// Subject: its id, or its network's token when it has none; empty for a
  /// layer's.
  session_station_dropped,
  /// The selected station or mark, left out. Subject as above.
  session_selection_dropped,
  /// A saved answer that was left out. Subject: the station's name.
  session_answer_dropped,
  /// The pair that the user made of a station, left out: its partner is of a
  /// network this version does not know, or of a layer that was left out.
  /// Subject: the id of the station that has no pair now.
  session_pair_dropped,
  /// Compare, left out with all its stations: this version does not know its
  /// range. Subject: empty.
  session_compare_dropped,
  /// Compare draws the observations: this version does not know what it drew,
  /// or it drew a layer that was left out. Subject: the measure's token.
  session_measure_replaced,
  /// A datum that a quantity cannot have, dropped: a quantity that was a
  /// file's own and is one of the registry now. Subject: its token.
  session_datum_dropped,
  /// A long range that no answer of the session is over: the usual one is
  /// taken, since nobody asked for it. Subject: `view` or `compare`.
  session_range_replaced,
};
/// A stable lower-case identifier, the same as the enumerator's name
/// (for logs and tests; user-facing text belongs to the app).
[[nodiscard]] std::string_view to_token(WarningCode code) noexcept;

/// `code` happened `count` times; `subject` says to what (a variable, a
/// station id, a value), and is empty when the code says it all.
struct Warning {
  WarningCode code;
  std::string subject{};
  std::size_t count{1};
  friend bool operator==(const Warning&, const Warning&) = default;
};

/// Appends `more` to `warnings`, in order: how the warnings of a later stage
/// follow those of an earlier one (Read::and_then, every reader).
inline void append(std::vector<Warning>& warnings, std::vector<Warning> more) {
  warnings.insert(warnings.end(), std::make_move_iterator(more.begin()),
                  std::make_move_iterator(more.end()));
}

/// Appends `w` when it counts something (`w.count > 0`): a reader tallies and
/// reports once, without an `if` per code.
inline void append_if_counted(std::vector<Warning>& warnings, Warning w) {
  if (w.count > 0) {
    warnings.push_back(std::move(w));
  }
}

}  // namespace mov::io
