// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// Help's "Keyboard shortcuts" (decision 101): every enabled command with
// keys, and its keys as the platform writes them. Built from the shell's
// commands (ShellActions.all), so it lists what the keys do now; a command
// not built yet is left out with its keys.
DialogFrame {
    id: dialog

    required property ShellActions actions

    title: qsTr("Keyboard shortcuts")
    glyph: Icons.keyboard

    ColumnLayout {
        objectName: "shortcutList"
        spacing: Tokens.space2

        Repeater {
            model: dialog.actions.all.filter(command => command.enabled && command.keys !== "")

            delegate: RowLayout {
                id: shortcutRow

                required property Command modelData

                Layout.fillWidth: true
                spacing: Tokens.space4

                TextLabel {
                    Layout.fillWidth: true
                    text: shortcutRow.modelData.text
                }

                // The keys on a key cap, as the search field shows its own.
                Rectangle {
                    implicitWidth: keys.implicitWidth + 2 * Tokens.space2
                    implicitHeight: keys.implicitHeight + 2 * Tokens.space1
                    radius: Tokens.radiusSmall
                    color: Tokens.surfaceSolid
                    border.color: Tokens.outlineStrong
                    border.width: Tokens.outlineWidth

                    TextLabel {
                        id: keys

                        anchors.centerIn: parent
                        text: shortcutRow.modelData.keysText
                        color: Tokens.textSecondary
                        font.weight: Tokens.weightSemiBold
                    }
                }
            }
        }
    }
}
