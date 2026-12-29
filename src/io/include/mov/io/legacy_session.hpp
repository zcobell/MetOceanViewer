// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The session files of v4 (`.mvs`, docs/legacy-formats.md section 10;
// docs/phase6-design.md section 7): a netCDF table with one row per data file
// and the settings of the chart. Read only: nothing writes them.
//
// The value says what the file says and no more. What v5 makes of a row (its
// form, its layer, the questions it asks) is the importer's.

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/line_style.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"

namespace mov::io {

/// The most rows a v4 session is read with.
inline constexpr std::size_t max_legacy_rows = 10'000;

/// A setting of a row, to name one that could not be taken over.
enum class LegacySetting : std::uint8_t {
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
  line_style,
  dflow_layer,
  dflow_variable,
};

/// A setting the file has and this reader cannot use.
struct UnusableSetting {
  LegacySetting setting;
  /// What the file has there, as UTF-8 and cut to
  /// ParseError::max_context_bytes. Empty for a number that was never written
  /// (v4 failed while it saved), and when the whole variable cannot be read.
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

/// What a session says of a file's kind: one kind, or two of which neither is
/// likelier. Version 3.0.2 numbered the kinds in another way than those after
/// it, and nothing in a file tells which numbered it: a later version that
/// saved the session again kept the number. A hint either way, for v4 itself
/// went by the file's name: detect_file decides.
class LegacyKindHint {
 public:
  explicit constexpr LegacyKindHint(LegacyFileKind only) noexcept
      : kinds_{only, only} {}
  constexpr LegacyKindHint(LegacyFileKind one, LegacyFileKind other) noexcept
      : kinds_{std::min(one, other), std::max(one, other)} {}

  /// One or two kinds, in the order of the enum. Of this hint: it must outlive
  /// the span.
  [[nodiscard]] constexpr std::span<const LegacyFileKind> candidates()
      const& noexcept {
    return std::span{kinds_}.first(kinds_.front() == kinds_.back() ? 1 : 2);
  }
  [[nodiscard]] std::span<const LegacyFileKind> candidates() const&& = delete;

  /// Whether the session can have meant a file of what detect_file found.
  [[nodiscard]] bool allows(FileType found) const noexcept;

  friend constexpr bool operator==(const LegacyKindHint&,
                                   const LegacyKindHint&) = default;

 private:
  std::array<LegacyFileKind, 2> kinds_;
};

/// The variable and layer a row names. v4 could leave them in the row of any
/// file, and none in that of a D-Flow FM file: the file's kind says whether
/// they count, not that they are there.
struct LegacyDflowChoice {
  /// The variable's name, or v4's name of one it derived.
  std::string variable;
  /// From 1. v4's default, 1, when the file has none that can be used.
  int layer;
  friend bool operator==(const LegacyDflowChoice&,
                         const LegacyDflowChoice&) = default;
};

/// A row: a data file and how v4 drew it.
///
/// An optional is empty, and `name` too, when the file does not say: it has no
/// variable for the setting (the version did not know it) or an empty text. The
/// default v4 had then is named at the setting; whoever needs one writes it.
/// They are empty as well when the file has something there that cannot be
/// used, and then the setting is in `unusable`. That holds for a variable that
/// is of another type or shape than v4's or cannot be read: it is in the
/// `unusable` of every row, and once in the warnings (`skipped_variable`).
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
  /// v4's default: WGS 84.
  std::optional<core::Epsg> crs;
  /// v4 drew value * scale + offset; its default: the values as they are. Empty
  /// when either half cannot be used, for the other alone draws a wrong line. A
  /// half the version did not know is v4's default for it.
  std::optional<core::Calibration> calibration;
  /// Added to every time: v4's hours, to the millisecond. v4's default: 0.
  std::optional<std::chrono::milliseconds> time_shift;
  /// True also when the file does not say, as in v4.
  bool shown;
  /// The nearest of ours: v4's dashes are long dashes, and both its dashes with
  /// dots are dots. What v4 drew solid is solid, and so is its "no line",
  /// which hid what `shown` says is there. v4's default: solid.
  std::optional<LineStyle> line_style;
  std::optional<LegacyDflowChoice> dflow;
  std::vector<UnusableSetting> unusable;
  friend bool operator==(const LegacyRow&, const LegacyRow&) = default;
};

/// A row that names no file.
struct RowFault {
  LegacyPathFault why;
  /// What the file has for a path, cut as UnusableSetting::found is.
  std::string found;
  /// The series name, to tell the user which; may be empty.
  std::string name;
  friend bool operator==(const RowFault&, const RowFault&) = default;
};

/// The dates v4 showed when "use all data" was off, as they are stored. v4 drew
/// a value when first <= t <= last, so the end is in it; t was the value's time
/// before the row's time shift. The user chose days, and the version chose the
/// time of day of `last`: 23:59:59, or 00:00:00 (version 4, and early ones),
/// which showed no more of that day than its first instant. Both are the wall
/// clock of the computer v4 ran on, whose time zone the file does not have;
/// here they are read as UTC.
struct LegacyDateRange {
  core::Time first;
  core::Time last;  // not before first
  friend constexpr bool operator==(const LegacyDateRange&,
                                   const LegacyDateRange&) = default;
};

/// "Use all data" was off, and the dates are not two dates in order; or whether
/// it was off is not to be read.
struct DateRangeFault {
  /// "<first> to <last>" as the file has them, each cut as
  /// UnusableSetting::found is; empty when it is the switch.
  std::string found;
  friend bool operator==(const DateRangeFault&,
                         const DateRangeFault&) = default;
};

/// Which of the settings that v5 does not import the session has, to say so
/// (docs/phase6-design.md section 7).
struct LegacyNotImported {
  bool title;
  bool axis_labels;
  /// v4 was told not to choose the y range itself.
  bool y_range;
  friend constexpr bool operator==(const LegacyNotImported&,
                                   const LegacyNotImported&) = default;
};

struct LegacySession {
  /// One per row of the file, in its order.
  std::vector<std::expected<LegacyRow, RowFault>> rows;
  /// nullopt: all data.
  std::expected<std::optional<LegacyDateRange>, DateRangeFault> dates;
  LegacyNotImported not_imported;
  friend bool operator==(const LegacySession&, const LegacySession&) = default;
};

/// Reads a v4 session, of any version of v4 (2.0 to 4.5). No file but `path`
/// is touched; the paths of its rows are values (resolve_legacy_path, from
/// `path`'s folder).
///
/// Only the dimension `ntimeseries` and the variable `timeseries_filename` are
/// required: `missing_dimension` and `missing_variable` without them,
/// `dimension_mismatch` when the variable is not over the dimension, an NcError
/// `type_mismatch` when it is not text, and the library's error when it cannot
/// be read. Any other variable whose type or shape is not v4's, or that cannot
/// be read, costs only itself: the warning `skipped_variable`, and see
/// LegacyRow. Names that are not UTF-8 are mended (`invalid_utf8_replaced`).
///
/// NcError `too_large`, whichever variable it is: over max_legacy_rows, chunks
/// of more elements than that (a chunk is read whole, and a small file can have
/// huge ones), or over 16 MiB of text or numbers in one variable, whatever
/// `ctx.limits` allows beyond that. A text over max_legacy_text_bytes is
/// unusable, one by one.
[[nodiscard]] std::expected<Read<LegacySession>, Error> read_legacy_session(
    const std::filesystem::path& path, const ReadContext& ctx);

}  // namespace mov::io
