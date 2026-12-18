// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A small pill-shaped button for filters and legends (docs/gui-design.md
// §6.4). A checkable chip is a check box to screen readers: checked, a
// filled pill; unchecked, an outlined one with secondary text. A chip that
// is not checkable is a button and always looks checked. Space and Enter
// press it; the focus ring shows on keyboard focus.
T.AbstractButton {
    id: control

    readonly property bool filled: !control.checkable || control.checked

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.implicitContentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.implicitContentHeight + control.topPadding + control.bottomPadding)
    horizontalPadding: Tokens.space3
    verticalPadding: 0
    opacity: control.enabled ? 1 : Tokens.disabledOpacity

    Accessible.role: control.checkable ? Accessible.CheckBox : Accessible.Button

    Keys.onReturnPressed: control.click()
    Keys.onEnterPressed: control.click()

    contentItem: TextLabel {
        text: control.text
        color: control.filled ? Tokens.textPrimary : Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
        font.weight: Tokens.weightMedium
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        // The chip carries the name.
        Accessible.ignored: true
    }

    background: Rectangle {
        implicitWidth: Tokens.chipHeight
        implicitHeight: Tokens.chipHeight
        radius: height / 2
        color: control.filled ? Tokens.surfaceSunken : "transparent"
        border.color: control.filled ? "transparent" : Tokens.outlineStrong
        border.width: Tokens.outlineWidth

        StateLayer {
            button: control
            color: Tokens.textPrimary
            radius: parent.radius
        }

        FocusRing {
            visible: control.visualFocus
            radius: parent.radius
        }
    }
}
