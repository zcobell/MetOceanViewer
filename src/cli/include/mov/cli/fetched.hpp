// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What a provider's fetch delivered, as the columns `fetch` writes. Pure.

#pragma once

#include <span>
#include <vector>

#include "mov/cli/network_command.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/io/part.hpp"

namespace mov::cli {

/// A CO-OPS value's columns: a series one, a pair its observed and
/// predicted halves (or the half that came: PartialPair), wind the one
/// component the choice names.
[[nodiscard]] std::vector<core::TimeSeries> columns_of(
    fetch::coops::Result value, const CoopsChoice& choice);

/// An NDBC part's columns: those of `wanted`, in its order, that the file
/// has; every column (in the part's order) when `wanted` is empty.
[[nodiscard]] std::vector<core::TimeSeries> columns_of(
    io::Part part, std::span<const core::QuantityId> wanted);

/// Whether any column has a sample.
[[nodiscard]] bool has_samples(std::span<const core::TimeSeries> columns);

}  // namespace mov::cli
