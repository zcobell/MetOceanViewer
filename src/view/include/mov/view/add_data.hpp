// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/enum_table.hpp"
#include "mov/io/file_type.hpp"

/// The rules of Add data (docs/gui-design.md section 4.9, decisions 55, 74
/// and 83): what is done with each kind of file, the states a file goes
/// through, and when a batch of files is added without the dialog. The
/// app's AddData runs them; nothing here touches a file.
namespace mov::view {

/// What Add data does with a file of a kind.
///
/// The two that read a file at once say where, not with what: the kind chooses
/// the reader (reader_of in src/app/add_data.cpp).
enum class AddRoute : std::uint8_t {
  /// Read on the netCDF queue, as a project layer: every reader that calls
  /// netCDF-C, which is not thread-safe.
  read_netcdf,
  /// Read on the pool, as a project layer: a reader of text.
  read_text,
  /// Read on the pool as a layer of marks, once the user has said the unit of
  /// its heights (HwmForm).
  read_marks,
  /// Looked into on the netCDF queue, and on the pool, before it is read: an
  /// output of ADCIRC, which leaves out some of what its layer needs
  /// (RunForm).
  inspect_netcdf,
  inspect_text,
  /// Read on the netCDF queue: a session of MetOceanViewer 4, each of whose
  /// files is then a file of the list of its own.
  import_legacy_session,
  /// A kind of ours that Add data does not take yet: listed as arriving in a
  /// later version, with the row's reason.
  later,
  /// No reader: listed as one that can't be read.
  unreadable,
};

/// Whether a file on this route is read with nothing asked first.
[[nodiscard]] constexpr bool reads_at_once(AddRoute route) noexcept {
  return route == AddRoute::read_netcdf or route == AddRoute::read_text;
}
/// Whether project layers come of a file on this route: of itself, or of the
/// files that it names.
[[nodiscard]] constexpr bool is_read(AddRoute route) noexcept {
  return route != AddRoute::later and route != AddRoute::unreadable;
}

/// A kind of file as Add data lists it.
struct FileKindInfo {
  io::FileType type;
  AddRoute route;
  /// What the file list calls the kind: "IMEDS".
  std::string_view label;
  /// Why it is not added, for `later` and `unreadable`; empty otherwise.
  std::string_view reason;
  /// The file chooser's patterns for the kind, space-separated ("*.nc
  /// *.nc4"), for the kinds that are read; empty for the others. Detection
  /// goes by content, not by name: the patterns only narrow the chooser.
  std::string_view patterns;
};

/// One row per io::FileType, in the enumeration's order.
inline constexpr std::array file_kind_table{
    FileKindInfo{.type = io::FileType::station_netcdf,
                 .route = AddRoute::read_netcdf,
                 .label = "Station netCDF",
                 .reason = {},
                 .patterns = "*.nc *.nc4"},
    FileKindInfo{.type = io::FileType::foreign_cf_netcdf,
                 .route = AddRoute::read_netcdf,
                 .label = "CF station netCDF",
                 .reason = {},
                 .patterns = "*.nc *.nc4"},
    FileKindInfo{.type = io::FileType::legacy_station_netcdf,
                 .route = AddRoute::read_netcdf,
                 .label = "Station netCDF (MetOceanViewer 4)",
                 .reason = {},
                 .patterns = "*.nc *.nc4"},
    FileKindInfo{.type = io::FileType::adcirc_netcdf,
                 .route = AddRoute::inspect_netcdf,
                 .label = "ADCIRC netCDF",
                 .reason = {},
                 .patterns = "*.nc *.nc4"},
    FileKindInfo{.type = io::FileType::dflow_netcdf,
                 .route = AddRoute::later,
                 .label = "D-Flow FM history",
                 .reason = "D-Flow FM files cannot be read yet.",
                 .patterns = {}},
    FileKindInfo{.type = io::FileType::imeds,
                 .route = AddRoute::read_text,
                 .label = "IMEDS",
                 .reason = {},
                 .patterns = "*.imeds *.txt *.dat"},
    FileKindInfo{.type = io::FileType::adcirc_ascii,
                 .route = AddRoute::inspect_text,
                 .label = "ADCIRC ASCII",
                 .reason = {},
                 .patterns = "*.61 *.62 *.71 *.72 *.91"},
    FileKindInfo{.type = io::FileType::hwm_csv,
                 .route = AddRoute::read_marks,
                 .label = "High-water marks",
                 .reason = {},
                 .patterns = "*.csv"},
    FileKindInfo{.type = io::FileType::session,
                 .route = AddRoute::later,
                 .label = "MetOceanViewer session",
                 .reason = "This version can't open sessions yet.",
                 .patterns = {}},
    FileKindInfo{.type = io::FileType::legacy_session,
                 .route = AddRoute::import_legacy_session,
                 .label = "MetOceanViewer 4 session",
                 .reason = {},
                 .patterns = "*.mvs"},
    FileKindInfo{.type = io::FileType::unrecognized_text,
                 .route = AddRoute::unreadable,
                 .label = "Unrecognized file",
                 .reason = "This isn't a format MetOceanViewer reads.",
                 .patterns = {}},
    FileKindInfo{.type = io::FileType::unsupported_netcdf,
                 .route = AddRoute::unreadable,
                 .label = "netCDF",
                 .reason = "This netCDF file holds no station time series "
                           "MetOceanViewer reads.",
                 .patterns = {}},
    FileKindInfo{.type = io::FileType::other_format_netcdf,
                 .route = AddRoute::unreadable,
                 .label = "netCDF",
                 .reason =
                     "This file is in a MetOceanViewer format this version "
                     "doesn't read.",
                 .patterns = {}},
};

static_assert(core::indexed_by_enumerator(file_kind_table,
                                          &FileKindInfo::type) and
              file_kind_table.back().type == io::FileType::other_format_netcdf);
static_assert(std::ranges::all_of(file_kind_table, [](const FileKindInfo& k) {
  const bool read = is_read(k.route);
  return not k.label.empty() and read == k.reason.empty() and
         read == not k.patterns.empty();
}));

/// The file chooser's name filters (Qt's "Label (*.a *.b)"): the station
/// files Add data reads, every pattern of file_kind_table's read kinds
/// once, in the table's order; the sessions of MetOceanViewer 4; then every
/// file, as detection goes by content.
[[nodiscard]] std::vector<std::string> add_name_filters();
/// Those of a chooser for such a session alone.
[[nodiscard]] std::vector<std::string> legacy_session_name_filters();

/// The kind's row.
[[nodiscard]] constexpr const FileKindInfo& file_kind(
    io::FileType type) noexcept {
  return file_kind_table[std::to_underlying(type)];
}

/// Where a file of Add data's list is (docs/gui-design.md section 4.9).
/// The first four are pending: queued, then running (detection and
/// inspection; the read and the layer's build), then one of the others. A
/// file that needs options goes back to queued once the user adds it.
enum class AddStatus : std::uint8_t {
  /// Waiting: for the netCDF queue or the pool, to be detected, inspected or
  /// read, or for one of the places that reads of text have on the pool.
  queued,
  /// Being detected, or inspected (AddRoute::inspect_netcdf, inspect_text).
  detecting,
  /// Being read and made into a layer.
  reading,
  /// A session names it, and it is being looked for in the folder that the user
  /// said.
  looking,
  /// It waits for the user, who says in the pane what the file does not
  /// (AddForm). No work of it is under way, and no other file waits for it.
  needs_options,
  /// Added as a project layer.
  added,
  /// A session whose files are in the list now
  /// (AddRoute::import_legacy_session).
  imported,
  /// It is not where the session that names it says.
  missing,
  /// It is on another computer than the session that names it, and nobody
  /// looked there: the user says whether to.
  elsewhere,
  /// A kind that arrives in a later version (AddRoute::later).
  later,
  /// No reader for it, or the read failed.
  unreadable,
  /// A folder: refused (decision 83).
  folder,
  /// The user cancelled it before it was added.
  cancelled,
};

/// Whether a file in `status` still has work under way.
[[nodiscard]] constexpr bool pending(AddStatus status) noexcept {
  return status == AddStatus::queued or status == AddStatus::detecting or
         status == AddStatus::reading or status == AddStatus::looking;
}

/// Where a file ended, or is: its status and how many warnings its read
/// gave (0 until it is read).
struct AddOutcome {
  AddStatus status;
  std::size_t warnings;
  friend constexpr bool operator==(const AddOutcome&,
                                   const AddOutcome&) = default;
};

/// Whether a file's outcome needs the dialog (decision 55): anything but a
/// pending file or one added without a warning, so a file that needs options
/// too. So with a session. A cancel is the user's own doing and needs no
/// dialog.
[[nodiscard]] constexpr bool needs_dialog(AddOutcome outcome) noexcept {
  return not pending(outcome.status) and
         outcome.status != AddStatus::cancelled and
         ((outcome.status != AddStatus::added and
           outcome.status != AddStatus::imported) or
          outcome.warnings > 0);
}

/// Decision 55: a batch of files ends silently, with no dialog (and a
/// success toast for the files added), when no file is pending and none
/// needs the dialog: each was added without a warning, or cancelled. False
/// for an empty batch.
[[nodiscard]] constexpr bool adds_silently(
    std::span<const AddOutcome> batch) noexcept {
  return not batch.empty() and
         std::ranges::none_of(batch, [](const AddOutcome& outcome) {
           return pending(outcome.status) or needs_dialog(outcome);
         });
}

}  // namespace mov::view
