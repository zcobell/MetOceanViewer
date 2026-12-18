// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// The sunken fill of a field (internal to the design module): TextField's
// and PickerField's background. Its outline shows while `outlined` (the
// field is hovered or focused), its FocusRing while `ringShown`.
Rectangle {
    required property bool outlined
    required property bool ringShown

    implicitHeight: Tokens.controlHeight
    radius: Tokens.radiusMedium
    color: Tokens.surfaceSunken
    border.color: outlined ? Tokens.outlineStrong : "transparent"
    border.width: Tokens.outlineWidth

    FocusRing {
        visible: parent.ringShown
        radius: parent.radius
    }
}
