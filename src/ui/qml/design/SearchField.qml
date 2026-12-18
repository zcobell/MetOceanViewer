// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// The search field (docs/gui-design.md §4.8, §6.6): a TextField with a
// search icon, which takes the accent while the field has focus, and the
// shortcut that focuses the field shown as a key cap while it does not.
// The key cap is only a hint: the shell owns the Shortcut. Escape clears
// what was typed; on an empty field it is left to the field's parent (to
// close the results).
TextField {
    id: control

    // The key sequence that focuses the field, as the platform writes it
    // ("Ctrl K", "⌘K"); no key cap when empty.
    property string shortcutHint: ""

    leftPadding: searchIcon.x + searchIcon.width + Tokens.space2
    rightPadding: keyCap.visible ? keyCap.width + 2 * Tokens.space2 : Tokens.space3

    Keys.onEscapePressed: event => {
        if (control.length > 0) {
            control.clear();
        } else {
            event.accepted = false;
        }
    }

    Icon {
        id: searchIcon

        x: Tokens.space3
        anchors.verticalCenter: parent.verticalCenter
        glyph: Icons.search
        color: control.activeFocus ? Tokens.accent : Tokens.textSecondary
    }

    Rectangle {
        id: keyCap

        objectName: "keyCap"
        anchors.right: parent.right
        anchors.rightMargin: Tokens.space2
        anchors.verticalCenter: parent.verticalCenter
        visible: control.shortcutHint !== "" && !control.activeFocus
        implicitWidth: keyCapLabel.implicitWidth + 2 * Tokens.space2
        implicitHeight: keyCapLabel.implicitHeight + 2 * Tokens.space1
        radius: Tokens.radiusSmall
        color: Tokens.surfaceSolid
        border.color: Tokens.outlineStrong
        border.width: Tokens.outlineWidth

        TextLabel {
            id: keyCapLabel

            anchors.centerIn: parent
            text: control.shortcutHint
            color: Tokens.textTertiary
            font.pixelSize: Tokens.overlineSize
            font.weight: Tokens.weightSemiBold
            Accessible.ignored: true
        }
    }
}
