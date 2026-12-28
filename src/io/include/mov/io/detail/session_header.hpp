// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// How a session of v5 is told from other files (docs/phase6-design.md section
// 6.3). Private to mov::io.

#pragma once

#include <string_view>

namespace mov::io::detail {

/// What the `format` of a session's first line says.
inline constexpr std::string_view session_format{"metoceanviewer-session"};

/// Whether `line` is the first line of a session: a JSON object whose `format`
/// is `session_format`. Whether its version can be read is not asked.
[[nodiscard]] bool is_session_header(std::string_view line);

}  // namespace mov::io::detail
