// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects

// A raised surface (internal to the design module): a rounded face with an
// outline, casting the shadow of an elevation token. The background of
// Card, Toast, ModalHost, Menu and PickerField's list; it fills the
// control's background.
Item {
    id: surface

    // Tokens.elevationCard or Tokens.elevationMenu.
    required property Elevation elevation
    // The face's fill: Tokens.surface for what may be frosted (a card, a
    // toast), Tokens.surfaceSolid for what stays solid (menus, dialogs).
    property color color: Tokens.surface
    property real radius: Tokens.radiusLarge

    // Casts the shadow only. Apart from the face, so that a renderer
    // without shader effects still draws the face. Solid: once G8 makes
    // the face translucent, it would show through, so G8 must cut the
    // face's shape out of it or draw the shadow another way.
    Rectangle {
        anchors.fill: parent
        radius: surface.radius
        color: Tokens.surfaceSolid
        layer.enabled: true
        layer.effect: MultiEffect {
            shadowEnabled: true
            shadowColor: surface.elevation.color
            shadowBlur: surface.elevation.blur
            shadowVerticalOffset: surface.elevation.verticalOffset
            blurMax: Tokens.shadowBlurMax
            autoPaddingEnabled: true
        }
    }

    Rectangle {
        objectName: "face" // what the controls' tests look for
        anchors.fill: parent
        radius: surface.radius
        color: surface.color
        border.color: Tokens.outline
        border.width: Tokens.outlineWidth
    }
}
