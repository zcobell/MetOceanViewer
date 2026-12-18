// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QMetaObject>
#include <Qt>

#include "mov/app/appearance.hpp"
#include "mov/view/color_scheme.hpp"

class QStyleHints;

namespace mov::ui {

/// The platform's color scheme (QStyleHints::colorScheme) as view's
/// SystemScheme. A scheme Qt adds later reads as unknown, that is light.
[[nodiscard]] view::SystemScheme to_system_scheme(
    Qt::ColorScheme scheme) noexcept;

/// Tells `appearance` the platform's color scheme now and on every
/// colorSchemeChanged of `hints` (docs/gui-design.md §6.2), until
/// `appearance` is destroyed or the returned connection is disconnected.
/// app sees no Qt Gui, so ui does this for it; the composition root calls
/// it with QGuiApplication::styleHints().
///
/// Nothing here writes the scheme back to `hints` yet. That writer (G8)
/// belongs in this unit, so that one object both reads and writes the
/// hints: once the app requests a scheme, colorSchemeChanged reports the
/// request, which must not reach Appearance::set_system_scheme.
QMetaObject::Connection follow_system_color_scheme(const QStyleHints& hints,
                                                   app::Appearance& appearance);

}  // namespace mov::ui
