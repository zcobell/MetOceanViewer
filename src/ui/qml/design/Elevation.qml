// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// A shadow token (Tokens.elevationCard, Tokens.elevationMenu), in the terms of
// RectangularShadow.
QtObject {
    // In pixels, as RectangularShadow.blur.
    required property real blur
    // In pixels, downwards.
    required property real verticalOffset
    // The shadow's color, its opacity in the alpha.
    required property color color
}
