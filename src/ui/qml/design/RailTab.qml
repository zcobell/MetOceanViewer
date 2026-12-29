// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// One tab of a Rail (docs/gui-design.md §6.4): an icon over its text.
//
//     RailTab { glyph: Icons.tune; text: qsTr("Units") }
//
// Current, it takes the accent on a tint of it and its icon fills. Space, Enter
// and a click make it current; the focus ring shows on keyboard focus.
ChoiceButton {
    id: control

    required property string glyph
    required text

    // The icon's and text's color, and the hover and press feedback's.
    readonly property color foreground: control.checked ? Tokens.textAccent : Tokens.textSecondary

    // The Rail lays the tabs out in a column and gives them their height,
    // not their width.
    width: control.implicitWidth
    implicitWidth: Tokens.railTabWidth
    implicitHeight: Tokens.railTabHeight
    padding: Tokens.space1

    // A tab, selected while current.
    Accessible.selected: control.checked

    contentItem: Item {
        Column {
            anchors.centerIn: parent
            spacing: Tokens.space1

            Icon {
                id: icon

                anchors.horizontalCenter: parent.horizontalCenter
                glyph: control.glyph
                filled: control.checked
                color: control.foreground
            }

            TextLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                text: control.text
                color: control.foreground
                font.pixelSize: Tokens.captionSize
                font.weight: control.checked ? Tokens.weightSemiBold : Tokens.weightMedium
                // The tab carries the name.
                Accessible.ignored: true
            }
        }
    }

    background: Rectangle {
        radius: Tokens.radiusMedium
        color: control.checked ? Tokens.accentSoft : "transparent"

        StateLayer {
            button: control
            color: control.foreground
            radius: parent.radius
        }

        FocusRing {
            visible: control.visualFocus
            radius: parent.radius
        }
    }
}
