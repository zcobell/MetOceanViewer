// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A one-line text field (docs/gui-design.md §6.4) on a sunken fill; its
// outline shows while it is hovered or focused, the focus ring on keyboard
// focus. Screen readers name it by its placeholder unless it sets
// Accessible.name (a field under a visible label takes the label's text).
// `invalid` marks what is typed as wrong: its outline takes the danger color,
// and screen readers hear `errorText` as its description.
T.TextField {
    id: control

    // What is typed cannot be used, and why: said to screen readers, and shown
    // by the field's user.
    property bool invalid: false
    property string errorText: ""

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
    Accessible.description: control.invalid ? control.errorText : ""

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

    // Drawn over the field's own outline.
    Rectangle {
        objectName: "invalidOutline"
        anchors.fill: parent
        visible: control.invalid
        radius: Tokens.radiusMedium
        color: "transparent"
        border.color: Tokens.danger
        border.width: Tokens.outlineWidth
    }

    background: FieldBackground {
        outlined: control.activeFocus || control.hovered
        ringShown: control.visualFocus
    }
}
