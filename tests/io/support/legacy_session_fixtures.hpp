// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// v4 sessions (`.mvs`) written at test time with netCDF-C itself: the
// variables of v4's writer (docs/legacy-formats.md 10.1), each of which can be
// left out, and columns that stop early, as a save that failed left them.

#pragma once

#include <cstddef>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace mov::test::ncgen {

/// A session. A column shorter than `files` leaves its last rows unwritten
/// (netCDF's fill, a NULL string); one that is empty is not written at all.
struct SessionNc {
  std::vector<std::string> files{"../data/run.61.nc"};
  std::vector<std::string> names{"Run"};
  std::vector<std::string> colors{"#0a64ff"};
  std::vector<double> kinds{0};
  /// The kinds as version 2 wrote them; the variable is a text when not empty.
  std::vector<std::string> kind_words{};
  std::vector<std::string> cold_starts{"2012-08-20 00:00:00"};
  std::vector<std::string> station_files{""};
  std::vector<double> x_shifts{0};
  std::vector<double> y_shifts{0};
  std::vector<double> multipliers{1};
  std::vector<double> shown{1};
  std::vector<double> epsg{4326};
  std::vector<std::string> dflow_variables{""};
  std::vector<double> layers{1};
  std::vector<double> line_styles{1};
  std::string title{"Title"};
  std::string x_label{"Date"};
  std::string y_label{"Level"};
  std::string first_day{"2012-08-20 00:00:00"};
  std::string last_day{"2012-08-31 00:00:00"};
  double y_min{-1};
  double y_max{4};
  double auto_days{1};
  double auto_y{1};
  /// Variables left out, by name without `timeseries_`.
  std::set<std::string> without{};
};

/// Every variable of v4's last version, by name without `timeseries_`, but
/// `filename`.
[[nodiscard]] const std::vector<std::string>& optional_session_variables();

/// Writes `session` to `path`. The kind is an int, as since version 3.
void make_session_nc(const std::filesystem::path& path,
                     const SessionNc& session);

/// `session` with its files as HDF5 strings of `width` bytes and no
/// terminator, as another program than v4 may write them. A longer path is
/// cut.
void make_fixed_width_session_nc(const std::filesystem::path& path,
                                 const SessionNc& session, std::size_t width);

/// The elements in a chunk of the texts and of the numbers.
struct SessionChunks {
  std::size_t texts;
  std::size_t numbers;
};

/// A session of `rows` rows over an unlimited dimension, of which only the
/// files, the names and the time shifts are written. The numbers are
/// compressed (netCDF-C compresses no strings), so that huge chunks of them
/// make a small file.
void make_chunked_session_nc(const std::filesystem::path& path,
                             std::size_t rows, const SessionChunks& chunks);

/// A session of one row with a time shift, its bytes on the disk spoiled after
/// their checksum was taken: a read of the variable fails, and of no other.
void make_damaged_session_nc(const std::filesystem::path& path);

}  // namespace mov::test::ncgen
