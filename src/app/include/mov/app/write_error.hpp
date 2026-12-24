// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The outcome of writing a data file (mov/app/export.hpp), on the pool or on
// the netCDF queue (mov/app/netcdf_queue.hpp).

#include <expected>
#include <variant>
#include <vector>

#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/warning.hpp"

namespace mov::app {

/// Why a file was not written: the writer's error (io::Cancelled for a stop),
/// or what threw.
using WriteError = std::variant<io::Error, fetch::Thrown>;

/// What the writer noticed about a file it wrote, or why it wrote none.
using Written = std::expected<std::vector<io::Warning>, WriteError>;

}  // namespace mov::app
