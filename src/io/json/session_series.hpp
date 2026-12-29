// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The series of a session read without the JSON parser: nearly all of a
// session's text is their numbers. Private to src/io/json/.

#pragma once

#include <expected>
#include <optional>
#include <string_view>

#include "../session_text.hpp"
#include "mov/core/cancelled.hpp"
#include "mov/io/read_limits.hpp"
#include "session_decode.hpp"

namespace mov::io::detail::session {

/// The data of a `series` line that is spelled as the writer spells one, and
/// what LineDecoder::parsed gives for it, bit for bit. Nullopt for every other
/// line, whatever is wrong or only different about it, with nothing taken from
/// `budget`: what it is, and where it is wrong, is for the JSON parser to say.
///
/// Also left to the parser are the numbers that need care: `-0`, and those
/// that are too small for a normal double or too large for any.
///
/// `stop` is polled each 65,536 values.
[[nodiscard]] std::expected<std::optional<DataLine>, core::Cancelled>
series_as_written(std::string_view line, MemoryBudget& budget,
                  const StopToken& stop);

}  // namespace mov::io::detail::session
