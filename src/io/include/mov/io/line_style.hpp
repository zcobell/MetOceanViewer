// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>

namespace mov::io {

/// How the lines of a layer of stations are drawn, as a session says it
/// (docs/session-format.md §3.1), and what a v4 session's style is here
/// (LegacyRow::line_style).
enum class LineStyle : std::uint8_t { solid, long_dashes, dotted };

}  // namespace mov::io
