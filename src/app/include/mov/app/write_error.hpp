// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The outcome of writing a data file (mov/app/export.hpp), on the pool or on
// the netCDF queue (mov/app/netcdf_queue.hpp).

#include <expected>
#include <variant>

#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_written.hpp"

namespace mov::app {

/// Why a data file was not written: the writer's error (io::Cancelled for a
/// stop), or what threw. The same type as ReadError (read_error.hpp), whose
/// to_message is titled for a read: of a write, take its body only. Not for an
/// image, whose painter fails in ways io::Error has no words for: that outcome
/// is a type of Export's own (docs/chart-design.md §6.4).
using WriteError = std::variant<io::Error, fetch::Thrown>;

/// What the writer tells about the file it wrote, or why it wrote none.
using Written = std::expected<io::FileWritten, WriteError>;

}  // namespace mov::app
