// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// Reads the block of a plain gauge's station (json_blocks.hpp writes it).
// Private to mov::io.

#pragma once

#include <cstddef>
#include <optional>
#include <string_view>

#include "../json_blocks.hpp"
#include "decode.hpp"
#include "mov/core/station.hpp"
#include "mov/io/detail/json.hpp"

namespace mov::io::detail::json {

/// The most series one station offers.
inline constexpr std::size_t max_offered_series = 4096;

/// What is kept of a block.
extern const Keep gauge_block_keep;

/// The block of a station of `network`. `path` is where its unknown members
/// and words are said to be. A series is nothing without its role, its native
/// datum and the unit of its heights, so a word for one that is not known
/// leaves out the series, and no other names it as its prediction. nullopt
/// for a gauge that has no series left, or a type that is not known.
[[nodiscard]] Decoded<std::optional<GaugeBlock>> gauge_block_of(
    Decoder& d, const Value& block, core::DataSource network,
    std::string_view path);

}  // namespace mov::io::detail::json
