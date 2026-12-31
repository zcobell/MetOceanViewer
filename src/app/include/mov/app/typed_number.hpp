// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <optional>

#include "mov/view/pairing_tolerance.hpp"

namespace mov::app {

/// The number the user typed, in their locale or with a decimal point. nullopt
/// for what is no number, and for nothing: what a blank field means is its
/// form's to say.
[[nodiscard]] std::optional<double> typed_number(QString text);

/// The tolerance the user typed, a whole number of meters as the settings file
/// has it: "1e3", "12.5" and "0x10" are none.
[[nodiscard]] std::optional<view::PairingTolerance> typed_tolerance(
    const QString& text);

}  // namespace mov::app
