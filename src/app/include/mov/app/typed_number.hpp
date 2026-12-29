// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <optional>

namespace mov::app {

/// The number the user typed, in their locale or with a decimal point; 0 for
/// nothing. nullopt for what is no number.
[[nodiscard]] std::optional<double> typed_number(QString text);

}  // namespace mov::app
