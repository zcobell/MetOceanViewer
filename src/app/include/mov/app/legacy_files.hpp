// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "mov/io/error.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/legacy_session.hpp"
#include "mov/io/read.hpp"
#include "mov/io/warning.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/legacy_import.hpp"

/// The files that a session of MetOceanViewer 4 names, on the disk. Every
/// function here waits for the disk, which can be another computer's: for a
/// worker, never the GUI thread.
namespace mov::app {

/// Where a file that a session names is.
enum class FilePlace : std::uint8_t {
  here,
  not_found,
  /// On another computer than the session. Nobody looked whether it is there:
  /// on Windows the look alone can send that computer the user's login.
  elsewhere,
};

/// What a file of a session is in Add data's list that is at `place` and is not
/// opened; nullopt for one that is here.
[[nodiscard]] std::optional<view::AddStatus> away_status(FilePlace place);

/// A row of a session, and where its file is. A link in the way was followed:
/// what `row` has of a file, or of a station file, is where it leads. The seed
/// names a station file only when that is here.
struct FoundRow {
  view::ImportedRow row;
  FilePlace place;
  friend bool operator==(const FoundRow&, const FoundRow&) = default;
};

/// A session of MetOceanViewer 4, its rows made ready for Add data.
struct FoundLegacySession {
  std::vector<std::expected<FoundRow, io::RowFault>> rows;
  std::expected<std::optional<io::LegacyDateRange>, io::DateRangeFault> dates;
  io::LegacyNotImported not_imported;
  std::vector<io::Warning> warnings;
};

/// Reads the session at `path` and looks for the files that it names, but for
/// those elsewhere. It calls netCDF-C: for the netCDF queue.
[[nodiscard]] std::expected<FoundLegacySession, io::Error> find_legacy_session(
    const std::filesystem::path& path, const io::ReadContext& ctx);

/// A file that was not found, or is elsewhere, and its station file.
struct MissingFile {
  std::filesystem::path name;
  std::optional<std::filesystem::path> station_name{};
};
/// The same in the folder that was looked in.
struct FileInFolder {
  FilePlace place = FilePlace::not_found;
  /// Where it is, or, of one elsewhere, where the link of its name leads. None
  /// when the folder has no such file.
  std::optional<io::LegacyLocation> location{};
  /// None when that is not here.
  std::optional<std::filesystem::path> station_file{};
  friend bool operator==(const FileInFolder&, const FileInFolder&) = default;
};
/// Looks in `folder` for each of `files`, by name, and not in the folders in
/// it: one answer for each, in their order. The only error is io::Cancelled.
[[nodiscard]] std::expected<std::vector<FileInFolder>, io::Error> look_in(
    const std::filesystem::path& folder, const std::vector<MissingFile>& files,
    const io::ReadContext& ctx);

}  // namespace mov::app
