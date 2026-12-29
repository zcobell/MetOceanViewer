// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// The sunken fill of a field (internal to the design module): TextField's
// and PickerField's background. Its outline shows while `outlined` (the
// field is hovered or focused), its FocusRing while `ringShown`; the outline is
// red while `invalid`.
Rectangle {
    required property bool outlined
    required property bool ringShown
    // Outlined in the color of a danger, whatever the two above say.
    property bool invalid: false

    implicitHeight: Tokens.controlHeight
    radius: Tokens.radiusMedium
    color: Tokens.surfaceSunken
    border.color: invalid ? Tokens.danger : outlined ? Tokens.outlineStrong : "transparent"
    border.width: Tokens.outlineWidth

    FocusRing {
        visible: parent.ringShown
        radius: parent.radius
    }
}
