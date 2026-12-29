// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The first-run card (docs/gui-design.md §6.6): what the app does, the
// drop hint, and, while the update check is on, a note that says so with
// a way to the setting (decision 76). The Shell shows it until the user
// dismisses it (FirstRun), and again on Help.
Card {
    id: card

    // Whether the update check is on (FirstRun.updateCheckOn).
    required property bool updateCheckOn
    // The search command's keys as the platform writes them.
    required property string searchKeys

    // Its title, which names it to screen readers.
    readonly property string heading: qsTr("Welcome to %1").arg(Application.displayName)

    signal dismissRequested
    signal updateSettingsRequested

    component StartTile: Rectangle {
        id: tile

        required property string glyph
        required property string title
        required property string body

        Layout.fillWidth: true
        // The tiles share the row equally.
        Layout.preferredWidth: 1
        implicitHeight: tileContent.implicitHeight + 2 * Tokens.space4
        radius: Tokens.radiusMedium
        color: Tokens.surfaceSunken

        ColumnLayout {
            id: tileContent

            anchors.fill: parent
            anchors.margins: Tokens.space4
            spacing: Tokens.space2

            Icon {
                glyph: tile.glyph
            }

            TextLabel {
                text: tile.title
                font.weight: Tokens.weightSemiBold
            }

            TextLabel {
                Layout.fillWidth: true
                text: tile.body
                color: Tokens.textSecondary
                font.pixelSize: Tokens.labelSize
                wrapMode: Text.Wrap
            }
        }
    }

    implicitWidth: Tokens.firstRunCardWidth
    padding: Tokens.space5
    Accessible.name: card.heading

    ColumnLayout {
        width: parent.width
        spacing: Tokens.space4

        RowLayout {
            spacing: Tokens.space3

            Icon {
                glyph: Icons.waving_hand
                color: Tokens.textAccent
            }

            ColumnLayout {
                spacing: 0

                TextLabel {
                    text: card.heading
                    font.pixelSize: Tokens.titleSize
                    font.weight: Tokens.weightSemiBold
                    // The card's name.
                    Accessible.ignored: true
                }

                TextLabel {
                    text: qsTr("Two ways to start. You can do both.")
                    color: Tokens.textSecondary
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Tokens.space3

            StartTile {
                glyph: Icons.ads_click
                title: qsTr("Pick a station")
                body: qsTr("Click a gauge or buoy on the map, or search with %1. Its data loads in the Details panel.").arg(card.searchKeys)
            }

            StartTile {
                glyph: Icons.upload_file
                title: qsTr("Add your data")
                body: qsTr("Station netCDF and IMEDS files. Drop them on the map, or use Add data in the Data panel.")
            }
        }

        RowLayout {
            objectName: "updateNote"
            Layout.fillWidth: true
            visible: card.updateCheckOn
            spacing: Tokens.space3

            Icon {
                glyph: Icons.system_update
            }

            TextLabel {
                Layout.fillWidth: true
                text: qsTr("%1 checks for a new version each time it starts.").arg(Application.displayName)
                color: Tokens.textSecondary
                font.pixelSize: Tokens.labelSize
                wrapMode: Text.Wrap
            }

            Button {
                objectName: "updateSettingsButton"
                variant: Button.Quiet
                text: qsTr("Update settings")
                onClicked: card.updateSettingsRequested()
            }
        }

        Button {
            objectName: "dismissButton"
            Layout.alignment: Qt.AlignRight
            text: qsTr("Dismiss")
            onClicked: card.dismissRequested()
        }
    }
}
