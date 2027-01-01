// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <string>
#include <string_view>

#include "mov/core/time.hpp"

namespace mov::io {

/// Appends `text` as a cell of a CSV, by the one rule for every CSV that is
/// written: RFC 4180 quoting for a comma, a double quote, CR or LF, and for a
/// semicolon too, which separates cells where a comma is decimal. A text that
/// starts with `= + - @`, a tab or a CR gets a `'` before it, or a spreadsheet
/// would run it as a formula. Numbers and times that a writer formats itself
/// are no text: `-1.5` is to stay a number.
void append_csv_text(std::string& out, std::string_view text);
/// The cell alone.
[[nodiscard]] std::string csv_text(std::string_view text);

/// Appends `time` as the one way a CSV has it, UTC to the millisecond:
/// "2015-07-01T00:06:00.000Z". A year outside 0000-9999 has as many digits as
/// it needs, and a minus sign where it is negative.
void append_csv_time(std::string& out, core::Time time);

}  // namespace mov::io
