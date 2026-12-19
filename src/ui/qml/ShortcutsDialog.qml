// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// Help's "Keyboard shortcuts" (decision 101): every enabled command with
// keys, and its keys as the platform writes them. Built from the shell's
// commands (ShellActions.all), so it lists what the keys do now; a command
// not built yet is left out with its keys. Then the map's own keys, which
// work while the map has the focus (Main.qml's mapKey; docs/gui-design.md
// §5.6): they are no commands, so they are listed here, as mapKey reads them.
DialogFrame {
    id: dialog

    required property ShellActions actions
    // What each of mapKey's keys does, and the keys. Keep it in step with
    // mapKey in Main.qml.
    readonly property var mapKeys: [
        {
            text: qsTr("Pan the map"),
            keys: qsTr("Arrow keys")
        },
        {
            text: qsTr("Zoom in"),
            keys: "+"
        },
        {
            text: qsTr("Zoom out"),
            keys: "-"
        },
        {
            text: qsTr("Reset the view"),
            keys: qsTr("Home")
        }
    ]

    title: qsTr("Keyboard shortcuts")
    glyph: Icons.keyboard

    // A row: what the keys do, then the keys on a key cap, as the search
    // field shows its own.
    component ShortcutRow: RowLayout {
        id: shortcutRow

        required property string text
        required property string keys

        Layout.fillWidth: true
        spacing: Tokens.space4

        TextLabel {
            Layout.fillWidth: true
            text: shortcutRow.text
        }

        Rectangle {
            implicitWidth: keyCap.implicitWidth + 2 * Tokens.space2
            implicitHeight: keyCap.implicitHeight + 2 * Tokens.space1
            radius: Tokens.radiusSmall
            color: Tokens.surfaceSolid
            border.color: Tokens.outlineStrong
            border.width: Tokens.outlineWidth

            TextLabel {
                id: keyCap

                anchors.centerIn: parent
                text: shortcutRow.keys
                color: Tokens.textSecondary
                font.weight: Tokens.weightSemiBold
            }
        }
    }

    ColumnLayout {
        objectName: "shortcutList"
        spacing: Tokens.space2

        Repeater {
            model: dialog.actions.all.filter(command => command.enabled && command.keys !== "")

            delegate: ShortcutRow {
                required property Command modelData

                text: modelData.text
                keys: modelData.keysText
            }
        }

        TextLabel {
            Layout.topMargin: Tokens.space2
            text: qsTr("On the map")
            font.weight: Tokens.weightSemiBold
        }

        Repeater {
            model: dialog.mapKeys

            delegate: ShortcutRow {
                required property var modelData

                text: modelData.text
                keys: modelData.keys
            }
        }
    }
}
