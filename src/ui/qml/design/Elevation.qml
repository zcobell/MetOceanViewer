// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// A shadow token (Tokens.elevation1, Tokens.elevation2), in the terms of
// MultiEffect's shadow: shadowBlur, shadowVerticalOffset, shadowColor.
QtObject {
    // 0 to 1, as MultiEffect.shadowBlur.
    required property real blur
    // In pixels, downwards.
    required property real verticalOffset
    // The shadow's color, its opacity in the alpha.
    required property color color
}
