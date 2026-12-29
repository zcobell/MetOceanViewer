// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>

#include "mov/core/geo.hpp"

/// Positions in words.
namespace mov::app::place_words {

/// "30.404° N, 87.211° W".
[[nodiscard]] QString position(const core::Location& at);

}  // namespace mov::app::place_words
