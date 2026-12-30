// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer.Design

// An action beside a small heading, as text in the accent color; a tint shows
// where it is pressed, and the focus ring on keyboard focus.
T.AbstractButton {
    id: control

    implicitWidth: control.implicitContentWidth + control.leftPadding + control.rightPadding
    implicitHeight: Tokens.chipHeight
    horizontalPadding: Tokens.space2
    verticalPadding: 0
    opacity: control.enabled ? 1 : Tokens.disabledOpacity
    focusPolicy: Qt.StrongFocus

    // Once however long it is held, as a Button.
    Keys.onReturnPressed: event => {
        if (!event.isAutoRepeat)
            control.click();
    }
    Keys.onEnterPressed: event => {
        if (!event.isAutoRepeat)
            control.click();
    }

    contentItem: TextLabel {
        text: control.text
        color: Tokens.textAccent
        font.pixelSize: Tokens.labelSize
        font.weight: Tokens.weightSemiBold
        verticalAlignment: Text.AlignVCenter
        // The button carries the name.
        Accessible.ignored: true
    }

    background: RowBackground {
        highlighted: control.hovered || control.pressed
        ringShown: control.visualFocus
    }
}
