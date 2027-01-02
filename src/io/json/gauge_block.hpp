// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// Reads the block of a plain gauge's station (json_blocks.hpp writes it).
// Private to mov::io.

#pragma once

#include <cstddef>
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
/// are said to be. A type, role, unit or native datum that is not known is
/// `bad_member` in any version, since a series is nothing without them; a
/// datum among the heights is an unknown token.
[[nodiscard]] Decoded<GaugeBlock> gauge_block_of(Decoder& d, const Value& block,
                                                 core::DataSource network,
                                                 std::string_view path);

}  // namespace mov::io::detail::json
