// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A tooltip (docs/gui-design.md §6.4): one line of plain text on a solid
// surface, centered above its parent, shown Tokens.toolTipDelay after it
// is asked to. A control declares its own, rather than the attached
// ToolTip.text, which would make a Basic tooltip, and closes it on Escape
// (a tooltip never has the focus to see the key; IconButton shows how). It fades
// in, and goes at once.
T.ToolTip {
    id: control

    x: control.parent ? (control.parent.width - control.implicitWidth) / 2 : 0
    y: -control.implicitHeight - Tokens.space1
    // A long text takes more lines.
    implicitWidth: Math.min(Tokens.toolTipMaxWidth, Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, Math.ceil(control.implicitContentWidth) + control.leftPadding + control.rightPadding))
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.implicitContentHeight + control.topPadding + control.bottomPadding)
    margins: Tokens.space2
    horizontalPadding: Tokens.space2
    verticalPadding: Tokens.space1
    delay: Tokens.toolTipDelay
    closePolicy: T.Popup.CloseOnPressOutsideParent | T.Popup.CloseOnReleaseOutsideParent

    enter: Tokens.motion ? control.fadeIn : null
    readonly property Transition fadeIn: Transition {
        NumberAnimation {
            property: "opacity"
            from: 0
            to: 1
            duration: Tokens.durationShort
            easing.type: Tokens.easing
        }
    }

    contentItem: TextLabel {
        text: control.text
        font.pixelSize: Tokens.labelSize
        wrapMode: Text.Wrap
        // The tooltip carries the name.
        Accessible.ignored: true
    }

    background: Rectangle {
        radius: Tokens.radiusSmall
        color: Tokens.surfaceSolid
        border.color: Tokens.outlineStrong
        border.width: Tokens.outlineWidth
    }
}
