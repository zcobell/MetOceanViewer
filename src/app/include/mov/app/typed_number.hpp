// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <optional>

namespace mov::app {

/// The number the user typed, in their locale or with a decimal point. nullopt
/// for what is no number, and for nothing: what a blank field means is its
/// form's to say.
[[nodiscard]] std::optional<double> typed_number(QString text);

}  // namespace mov::app
