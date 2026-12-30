// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// The sunken fill of a field: the background of TextField, PickerField and
// FieldButton, and of a box of the app's that stands among them. Its outline
// shows while `outlined` (the field is hovered or focused), and in the color of
// a danger while what it holds is `invalid`; its FocusRing while `ringShown`.
Rectangle {
    id: fill

    property bool invalid: false
    required property bool outlined
    required property bool ringShown

    objectName: "fieldBackground"
    implicitHeight: Tokens.controlHeight
    radius: Tokens.radiusMedium
    color: Tokens.surfaceSunken
    border.color: fill.invalid ? Tokens.danger : fill.outlined ? Tokens.outlineStrong : "transparent"
    border.width: Tokens.outlineWidth

    FocusRing {
        visible: parent.ringShown
        radius: parent.radius
    }
}
