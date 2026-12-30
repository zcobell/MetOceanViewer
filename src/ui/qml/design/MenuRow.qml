// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// One row of a Menu (docs/gui-design.md §6.4): an icon, its text, an
// optional second line of detail, and at the right a hint (the shortcut, or
// what is chosen now) and, for a submenu, a chevron. The row of a submenu has
// that Menu's `glyph`, `detail` and `hint`.
//
//     MenuRow {
//         glyph: Icons.settings
//         text: qsTr("Settings")
//         shortcutHint: "Ctrl ,"
//         onTriggered: settings.open()
//     }
//
// A checkable row shows a check mark in the icon's place while checked,
// and nothing there otherwise: it draws no glyph. The Menu makes a row
// for each nested Menu (its `delegate`). The arrow keys highlight a row,
// Space and Enter trigger it; the focus ring shows on the row the keys
// reached. Screen readers hear the detail and the hint as the row's
// description.
T.MenuItem {
    id: control

    // An Icons codepoint drawn before the text; none when empty (the text
    // stays aligned with the other rows'). Unused by a checkable row.
    property string glyph: (control.subMenu as Menu)?.glyph ?? ""
    // A second line under the text, in a smaller, lighter type.
    property string detail: (control.subMenu as Menu)?.detail ?? ""
    // The shortcut shown at the right ("Ctrl ,"), or the value that the row
    // would change ("+0.12 m"). Text only: the shortcut itself is the caller's
    // Shortcut or Action.
    property string shortcutHint: (control.subMenu as Menu)?.hint ?? ""

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.implicitContentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.implicitContentHeight + control.topPadding + control.bottomPadding)
    horizontalPadding: Tokens.space2
    verticalPadding: Tokens.space2
    spacing: Tokens.space2
    opacity: control.enabled ? 1 : Tokens.disabledOpacity

    Accessible.description: [control.detail, control.shortcutHint].filter(part => part !== "").join(", ")

    // A key that opens this row's submenu tells the submenu (see
    // Menu.openedFromKeyboard), then goes on to Qt.
    Keys.onPressed: event => {
        const submenu = control.subMenu as Menu;
        const opening = [control.mirrored ? Qt.Key_Left : Qt.Key_Right, Qt.Key_Space, Qt.Key_Return, Qt.Key_Enter];
        if (submenu && opening.includes(event.key))
            submenu.openedFromKeyboard = true;
        event.accepted = false;
    }

    contentItem: Item {
        // An empty detail is 0 wide. It is asked for all the same: the first
        // question lays the text out, which is a binding loop once it has one.
        implicitWidth: leading.width + control.spacing + Math.max(label.implicitWidth, detailLabel.implicitWidth) + trailing.implicitWidth
        // The text's: the icon is centered on it.
        implicitHeight: texts.implicitHeight

        Icon {
            id: leading

            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            width: Tokens.iconSize
            glyph: control.checkable ? (control.checked ? Icons.check : "") : control.glyph
            color: control.checkable ? Tokens.textAccent : Tokens.textSecondary
        }

        // The text and its detail, eliding in the room the row leaves.
        Column {
            id: texts

            anchors.left: leading.right
            anchors.leftMargin: control.spacing
            anchors.right: trailing.left
            anchors.verticalCenter: parent.verticalCenter

            TextLabel {
                id: label

                width: parent.width
                text: control.text
                // The row carries the name.
                Accessible.ignored: true
            }

            TextLabel {
                id: detailLabel

                width: parent.width
                visible: control.detail !== ""
                text: control.detail
                color: Tokens.textTertiary
                font.pixelSize: Tokens.captionSize
                Accessible.ignored: true
            }
        }

        // The hint, then a submenu's chevron, at the right edge.
        Item {
            id: trailing

            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            implicitWidth: (control.shortcutHint !== "" ? hint.implicitWidth : 0) + (control.subMenu !== null ? chevron.implicitWidth : 0)

            TextLabel {
                id: hint

                anchors.right: control.subMenu !== null ? chevron.left : parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: control.shortcutHint !== ""
                // The least gap between the text and the hint.
                leftPadding: Tokens.space6
                text: control.shortcutHint
                color: Tokens.textTertiary
                font.pixelSize: Tokens.captionSize
                Accessible.ignored: true
            }

            Icon {
                id: chevron

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: control.subMenu !== null
                glyph: Icons.chevron_right
                color: Tokens.textTertiary
            }
        }
    }

    background: RowBackground {
        implicitHeight: Tokens.controlHeight
        highlighted: control.highlighted
        // Keyboard focus, or the first row of a submenu a key opened.
        ringShown: control.visualFocus || (control.activeFocus && control.focusReason === Qt.PopupFocusReason && (control.menu as Menu)?.openedFromKeyboard === true)
    }
}
