// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The outcome of a read on the netCDF queue (mov/app/netcdf_queue.hpp).

#include <expected>
#include <variant>

#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"

namespace mov::app {

/// Why a queued read has no value: the reader's error, or what it threw.
using ReadError = std::variant<io::Error, fetch::Thrown>;

/// A queued read's outcome.
template <class V>
using QueuedRead = std::expected<V, ReadError>;

}  // namespace mov::app
