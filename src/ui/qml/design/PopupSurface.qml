// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Effects

// The surface of a popup, a Menu or a PickerField's list (internal to the
// design module): solid, outlined, rounded like a card, and lifted by the
// menu shadow (Tokens.elevationMenu). A popup's background.
Item {
    // Casts the shadow only, apart from the face, as in Card: a renderer
    // without shader effects still draws the face.
    Rectangle {
        anchors.fill: parent
        radius: Tokens.radiusLarge
        color: Tokens.surfaceSolid
        layer.enabled: true
        layer.effect: MultiEffect {
            shadowEnabled: true
            shadowColor: Tokens.elevationMenu.color
            shadowBlur: Tokens.elevationMenu.blur
            shadowVerticalOffset: Tokens.elevationMenu.verticalOffset
            blurMax: Tokens.shadowBlurMax
            autoPaddingEnabled: true
        }
    }

    Rectangle {
        objectName: "face"
        anchors.fill: parent
        radius: Tokens.radiusLarge
        color: Tokens.surfaceSolid
        border.color: Tokens.outline
        border.width: Tokens.outlineWidth
    }
}
