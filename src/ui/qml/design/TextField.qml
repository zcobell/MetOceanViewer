// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A one-line text field (docs/gui-design.md §6.4) on a sunken fill; its
// outline shows while it is hovered or focused, the focus ring on keyboard
// focus. Screen readers name it by its placeholder unless it sets
// Accessible.name (a field under a visible label takes the label's text).
T.TextField {
    id: control

    // Focus that came from the keyboard (Tab, Backtab, a shortcut), not a
    // click: a Control's visualFocus, which a TextField lacks.
    readonly property bool visualFocus: control.activeFocus && (control.focusReason === Qt.TabFocusReason || control.focusReason === Qt.BacktabFocusReason || control.focusReason === Qt.ShortcutFocusReason)

    implicitWidth: control.implicitBackgroundWidth + control.leftInset + control.rightInset || Math.max(control.contentWidth, placeholder.implicitWidth) + control.leftPadding + control.rightPadding
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.contentHeight + control.topPadding + control.bottomPadding, placeholder.implicitHeight + control.topPadding + control.bottomPadding)
    leftPadding: Tokens.space3
    rightPadding: Tokens.space3
    topPadding: 0
    bottomPadding: 0
    color: Tokens.textPrimary
    placeholderTextColor: Tokens.textSecondary
    selectionColor: Tokens.accent
    selectedTextColor: Tokens.textOnAccent
    font.pixelSize: Tokens.bodySize
    verticalAlignment: TextInput.AlignVCenter
    opacity: control.enabled ? 1 : Tokens.disabledOpacity

    Accessible.name: control.placeholderText

    TextLabel {
        id: placeholder

        x: control.leftPadding
        y: control.topPadding
        width: control.width - control.leftPadding - control.rightPadding
        height: control.height - control.topPadding - control.bottomPadding
        visible: control.length === 0 && control.preeditText === ""
        text: control.placeholderText
        color: control.placeholderTextColor
        verticalAlignment: control.verticalAlignment
        // The field carries the name.
        Accessible.ignored: true
    }

    background: Rectangle {
        implicitHeight: Tokens.controlHeight
        radius: Tokens.radiusMedium
        color: Tokens.surfaceSunken
        border.color: control.activeFocus || control.hovered ? Tokens.outlineStrong : "transparent"
        border.width: Tokens.outlineWidth

        FocusRing {
            visible: control.visualFocus
            radius: parent.radius
        }
    }
}
