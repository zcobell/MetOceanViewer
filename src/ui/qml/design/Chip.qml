// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A small pill-shaped button for filters and legends (docs/gui-design.md
// §6.4). A checkable chip is a check box to screen readers: checked, a
// filled pill; unchecked, one outlined in Tokens.outlineControl with
// secondary text. A chip that is not checkable is a button and always
// looks checked. Space and Enter press it; the focus ring shows on
// keyboard focus.
T.AbstractButton {
    id: control

    // It lies on a sunken surface, whose color its own fill would be.
    property bool onSunken: false

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.implicitContentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.implicitContentHeight + control.topPadding + control.bottomPadding)
    horizontalPadding: Tokens.space3
    verticalPadding: 0
    opacity: control.enabled ? 1 : Tokens.disabledOpacity
    // Click focus on every platform: Qt gives buttons Qt.TabFocus on macOS,
    // where a click would not focus one, and FocusReturn would have
    // nothing to give back to (the checklist of gui-design §6.4).
    focusPolicy: Qt.StrongFocus

    Accessible.role: control.checkable ? Accessible.CheckBox : Accessible.Button

    Keys.onReturnPressed: control.click()
    Keys.onEnterPressed: control.click()

    QtObject {
        id: look

        readonly property bool filled: !control.checkable || control.checked
        readonly property color foreground: look.filled ? Tokens.textPrimary : Tokens.textSecondary
    }

    contentItem: TextLabel {
        text: control.text
        color: look.foreground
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
        color: !look.filled ? "transparent" : control.onSunken ? Tokens.surfaceSolid : Tokens.surfaceSunken
        border.color: look.filled ? "transparent" : Tokens.outlineControl
        border.width: Tokens.outlineWidth

        StateLayer {
            button: control
            color: look.foreground
            radius: parent.radius
        }

        FocusRing {
            visible: control.visualFocus
            radius: parent.radius
        }
    }
}
