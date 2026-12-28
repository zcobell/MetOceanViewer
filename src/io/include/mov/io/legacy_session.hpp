// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The session files of v4 (`.mvs`, docs/legacy-formats.md section 10;
// docs/phase6-design.md section 7): a netCDF table with one row per data file
// and the settings of the chart. Read only: nothing writes them.
//
// The value says what the file says and no more. What v5 makes of a row (its
// form, its layer, the questions it asks) is the importer's.

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"

namespace mov::io {

/// The most rows a v4 session is read with.
inline constexpr std::size_t max_legacy_rows = 10'000;

/// A setting of a session, to name one that could not be taken over.
enum class LegacySetting : std::uint8_t {
  // of a row
  name,
  color,
  kind,
  cold_start,
  station_file,
  crs,
  multiplier,
  y_shift,
  time_shift,
  shown,
  dflow_layer,
  dflow_variable,
  line_style,
  // of the chart
  title,
  x_label,
  y_label,
  days,
  y_range,
};

/// A setting the file has and this reader cannot use, so that the value holds
/// the setting's default.
struct UnusableSetting {
  LegacySetting setting;
  /// What the file has there, as UTF-8 and cut to
  /// ParseError::max_context_bytes. Empty for a number that was never written
  /// (v4 failed while it saved).
  std::string found;
  friend bool operator==(const UnusableSetting&,
                         const UnusableSetting&) = default;
};

struct LegacyColor {
  std::uint8_t red;
  std::uint8_t green;
  std::uint8_t blue;
  friend constexpr bool operator==(LegacyColor, LegacyColor) = default;
};

/// The kinds of data file v4 read.
enum class LegacyFileKind : std::uint8_t {
  adcirc_netcdf,
  dflow_netcdf,
  station_netcdf,  // v4's own, "generic netCDF"
  adcirc_ascii,
  imeds,
};

/// The kind as detect_file names it.
[[nodiscard]] FileType file_type_of(LegacyFileKind kind) noexcept;

/// What a session says of a file's kind. A hint: v4 went by the file's name,
/// and its version 3.0.2 numbered the kinds in another way than those after
/// it, which its files do not show. detect_file decides.
struct LegacyKindHint {
  LegacyFileKind kind;
  /// What the same number meant to version 3.0.2, when that is another kind
  /// and the file can be that old.
  std::optional<LegacyFileKind> in_3_0_2{};

  /// Whether the session can have meant `other`.
  [[nodiscard]] constexpr bool allows(LegacyFileKind other) const noexcept {
    return other == kind or other == in_3_0_2;
  }
  friend constexpr bool operator==(const LegacyKindHint&,
                                   const LegacyKindHint&) = default;
};

enum class LegacyLineStyle : std::uint8_t {
  none,
  solid,
  dash,
  dash_dot,
  dash_dot_dot,
};

/// What a row of a D-Flow FM file shows.
struct LegacyDflowChoice {
  /// The variable's name, or v4's name of one it derived.
  std::string variable;
  /// From 1.
  int layer;
  friend bool operator==(const LegacyDflowChoice&,
                         const LegacyDflowChoice&) = default;
};

/// A row: a data file and how v4 drew it. A setting the session has no
/// variable for (its version did not know it), or an empty text, has the
/// default v4 used, silently; one that is there and cannot be used has the
/// default too and is listed in `unusable`.
struct LegacyRow {
  LegacyPath file;
  /// The series name; may be empty.
  std::string name;
  std::optional<LegacyColor> color;
  std::optional<LegacyKindHint> kind;
  /// The start of an ADCIRC run, read as UTC (v4 read it in the computer's
  /// time zone). v4 wrote a time for every file, the moment it was added when
  /// nobody chose one, so of any other kind of file it says nothing.
  std::optional<core::Time> cold_start;
  /// The station list of an ADCIRC ASCII file.
  std::optional<LegacyPath> station_file;
  core::Epsg crs;
  /// v4 drew value * scale + offset.
  core::Calibration calibration;
  /// Added to every time: v4's hours, to the millisecond.
  std::chrono::milliseconds time_shift;
  bool shown;
  std::optional<LegacyDflowChoice> dflow;
  LegacyLineStyle line_style;
  std::vector<UnusableSetting> unusable;
  friend bool operator==(const LegacyRow&, const LegacyRow&) = default;
};

/// A row that names no file.
struct RowFault {
  LegacyPathFault why;
  /// The series name, to tell the user which; may be empty.
  std::string name;
  friend bool operator==(const RowFault&, const RowFault&) = default;
};

/// The days v4 showed when "use all data" was off. Its picker had no time of
/// day.
struct LegacyDays {
  std::chrono::sys_days first;
  std::chrono::sys_days last;
  friend constexpr bool operator==(const LegacyDays&,
                                   const LegacyDays&) = default;
};

struct LegacyYRange {
  double min;
  double max;
  friend constexpr bool operator==(const LegacyYRange&,
                                   const LegacyYRange&) = default;
};

struct LegacySession {
  /// One per row of the file, in its order.
  std::vector<std::expected<LegacyRow, RowFault>> rows;
  std::string title;
  std::string x_label;
  std::string y_label;
  /// Only when v4 was told not to use all data.
  std::optional<LegacyDays> days;
  /// Only when v4 was told not to choose the range itself.
  std::optional<LegacyYRange> y_range;
  std::vector<UnusableSetting> unusable;
  friend bool operator==(const LegacySession&, const LegacySession&) = default;
};

/// Reads a v4 session, of any version of v4 (2.0 to 4.5). No file but `path`
/// is touched; the paths of its rows are values (resolve_legacy_path, from
/// `path`'s folder).
///
/// Only the dimension `ntimeseries` and the variable `timeseries_filename` are
/// required: `missing_dimension` and `missing_variable` without them,
/// `dimension_mismatch` when the variable is not over the dimension, an NcError
/// `type_mismatch` when it is not text. Any other variable whose type or shape
/// is not v4's counts as absent, with the warning `skipped_variable`. Names
/// and labels that are not UTF-8 are mended (`invalid_utf8_replaced`, by
/// variable).
///
/// NcError `too_large`: over max_legacy_rows, or over 16 MiB of text or
/// numbers in one variable, whatever `ctx.limits` allows beyond that. A text
/// over max_legacy_text_bytes is unusable, one by one.
[[nodiscard]] std::expected<Read<LegacySession>, Error> read_legacy_session(
    const std::filesystem::path& path, const ReadContext& ctx);

}  // namespace mov::io
