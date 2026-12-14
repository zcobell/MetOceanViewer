// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Errors, unit labels and warnings as English text for the app
// (docs/providers-design.md §6.9): fetch's describe() and printable()
// (mov/fetch/describe.hpp, the one place where they become text), and the
// API key, which is never printed.

#include <string>

#include "mov/fetch/describe.hpp"
#include "mov/providers/api_key.hpp"

namespace mov::providers {

using fetch::describe;
using fetch::printable;

/// "<redacted>": the key is never printed.
[[nodiscard]] std::string describe(const ApiKey& key);

}  // namespace mov::providers
