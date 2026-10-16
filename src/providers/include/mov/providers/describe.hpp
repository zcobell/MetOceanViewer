// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Errors, unit labels and warnings as English text for the edges, the app
// and the CLI (docs/providers-design.md §6.9). Below this layer errors carry
// no text (CD §2.12). Text a server sent (a service message, a subject, a
// parse context) is escaped: every control byte, and DEL, as \xNN; the rest
// is kept, so the UI shows it as plain text and a terminal cannot be driven
// by it. No API key is ever printed.

#include <string>
#include <string_view>

#include "mov/fetch/error.hpp"
#include "mov/io/error.hpp"
#include "mov/io/warning.hpp"
#include "mov/providers/api_key.hpp"

namespace mov::providers {

/// Server text made safe to show: control bytes (below 0x20, and 0x7F) as
/// `\xNN`, everything else as it is.
[[nodiscard]] std::string escape_server_text(std::string_view text);

[[nodiscard]] std::string describe(const fetch::Failure& failure);
[[nodiscard]] std::string describe(const fetch::Error& error);
[[nodiscard]] std::string describe(const io::Error& error);
[[nodiscard]] std::string describe(const fetch::UnitLabel& unit);
[[nodiscard]] std::string describe(const fetch::Warning& warning);
[[nodiscard]] std::string describe(const io::Warning& warning);
/// "<redacted>": the key is never printed.
[[nodiscard]] std::string describe(const ApiKey& key);

}  // namespace mov::providers
