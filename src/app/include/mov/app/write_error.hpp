// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What an export ends in (mov/app/export.hpp), and its writes on the pool or
// on the netCDF queue (mov/app/netcdf_queue.hpp).

#include <cstdint>
#include <expected>
#include <variant>

#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_written.hpp"

namespace mov::app {

/// Why a file could not be written, whatever is in it: the writer's error
/// (io::Cancelled for a stop), or what threw. The same type as ReadError
/// (read_error.hpp), whose to_message is titled for a read: of a write, take
/// its body only.
using WriteError = std::variant<io::Error, fetch::Thrown>;

/// What the writer tells about the file it wrote, or why it wrote none.
using Written = std::expected<io::FileWritten, WriteError>;

/// Why there are no bytes of an image to write.
enum class ImageExportError : std::uint8_t {
  /// The picture has no panes: its page is too small for them (chart_picture).
  no_room,
  /// The image could not be made or painted on: not enough memory.
  paint_begin_failed,
  /// It could not be turned into a file's bytes.
  encode_failed,
};

/// Why an export wrote no file: a writer's error, a cancel among them, or an
/// image's own.
using ExportError = std::variant<WriteError, ImageExportError>;
/// The error of an export that was told to stop.
[[nodiscard]] inline ExportError export_cancelled() {
  return WriteError{io::Error{io::Cancelled{}}};
}
/// What an export ends in. A Written converts to it.
using Exported = std::expected<io::FileWritten, ExportError>;

}  // namespace mov::app
