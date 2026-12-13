// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the provider specs share between a parsed body and a stage's value
// (docs/providers-design.md §5.4): the part of a unit's slots, whether it has
// rows, and the plan-order fold of the parts.

#include <expected>
#include <vector>

#include "mov/core/timeseries.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/part.hpp"
#include "mov/io/read.hpp"

namespace mov::fetch {

/// The columns of a unit's slots in one part, in slot order. Slots of one
/// unit hold distinct quantities (a CO-OPS pair: water_level and
/// water_level_prediction); a column a later slot repeats is not added
/// twice (the first slot's is kept).
[[nodiscard]] io::Part parts_of(std::vector<SlotResult<io::Part>> results);

/// Whether any column of the part has a row.
[[nodiscard]] bool part_has_rows(const io::Part& part) noexcept;

/// io::fold over the parts, its merge error lifted.
[[nodiscard]] std::expected<io::Read<io::Part>, Error> fold_parts(
    std::vector<io::Part> parts);

/// A part's columns as series, in key order.
[[nodiscard]] std::vector<core::TimeSeries> columns_of(io::Part part);

}  // namespace mov::fetch
