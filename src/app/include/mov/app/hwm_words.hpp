// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <QString>
#include <cstdint>

#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"

/// The words for a high-water mark and for a class of them, in the legend, the
/// mark's card and its label on the map. Heights are in the display units,
/// whatever unit the file is in. A mark is told by its place in the file,
/// counted from 1.
namespace mov::app::hwm_words {

/// Whether `value` still has a sign once it is written with `decimals`: −0.004
/// with two is "0.00".
[[nodiscard]] bool shows_sign(double value, int decimals);
/// "1.10", "−0.33", with U+2212; "0.00" when it rounds to that.
[[nodiscard]] QString number(const QLocale& locale, double value, int decimals);
/// "2.77 m".
[[nodiscard]] QString height(const QLocale& locale, core::Length height,
                             core::LengthUnit unit);
/// "+0.55 m", "−0.55 m", with U+2212; "0.00 m" when it rounds to that.
[[nodiscard]] QString error(const QLocale& locale, core::Length error,
                            core::LengthUnit unit);

/// How high the water stood over the ground, "2.27 m"; empty where the ground
/// is above it, which no depth can say.
[[nodiscard]] QString depth(const QLocale& locale,
                            const core::HighWaterMark& mark,
                            core::LengthUnit unit);

/// What a category of `classes` holds: "below −1.5 m", "−1.5 to −1.0 m",
/// "1.5 m or more", with as many decimals as keep the breaks right
/// (view::break_decimals); "dry in the model". An error on a break is in the
/// class above it.
[[nodiscard]] QString range(const QLocale& locale,
                            const core::ErrorClasses& classes,
                            core::HwmCategory category, core::LengthUnit unit);

/// "Mark 74".
[[nodiscard]] QString name(const QLocale& locale, std::uint32_t mark);
/// "Mark 74 · +0.55 m", "Mark 74 · dry": beside it on the map.
[[nodiscard]] QString label(const QLocale& locale, std::uint32_t place,
                            const core::HighWaterMark& mark,
                            core::LengthUnit unit);

}  // namespace mov::app::hwm_words
