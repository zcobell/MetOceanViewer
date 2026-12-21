// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQml.Models
import QtQuick.Layouts
import MetOceanViewer.Design

// The Data tab (docs/gui-design.md §6.6): "Observation networks", one row
// per row of StationLayers' `rows` (each provider's ProviderRow, then its
// station types' TypeRows), then "Projects": a ProjectRow per project
// layer, the drop zone (large while there is none, a line after them) and
// the Add data button. A drop lands anywhere in the window
// (AddDataDropArea); the zone says so.
ColumnLayout {
    id: panel

    required property StationLayers stationLayers
    required property ProjectLayerListModel projectLayers
    required property Command addData

    readonly property bool hasProjects: panel.projectLayers.count > 0

    spacing: Tokens.space3

    SectionHeading {
        text: qsTr("Observation networks")
    }

    Repeater {
        model: panel.stationLayers.rows

        delegate: DelegateChooser {
            role: "isProvider"

            DelegateChoice {
                roleValue: true

                ProviderRow {
                    rows: panel.stationLayers.rows
                }
            }

            DelegateChoice {
                roleValue: false

                TypeRow {
                    rows: panel.stationLayers.rows
                }
            }
        }
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.topMargin: Tokens.space1
        implicitHeight: Tokens.outlineWidth
        color: Tokens.divider
    }

    SectionHeading {
        text: qsTr("Projects")
    }

    Repeater {
        model: panel.projectLayers

        delegate: ProjectRow {
            layers: panel.projectLayers
        }
    }

    // The drop zone: the empty state, or a line after the rows.
    Rectangle {
        objectName: "dropZone"
        Layout.fillWidth: true
        implicitHeight: (panel.hasProjects ? dropLine.implicitHeight : dropHint.implicitHeight) + 2 * (panel.hasProjects ? Tokens.space2 : Tokens.space5)
        radius: Tokens.radiusMedium
        color: Tokens.surfaceSunken
        border.color: Tokens.outlineStrong
        border.width: Tokens.outlineWidth

        TextLabel {
            id: dropLine

            anchors.centerIn: parent
            width: parent.width - 2 * Tokens.space4
            visible: panel.hasProjects
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("Drop more files here or anywhere on the map")
            color: Tokens.textSecondary
            font.pixelSize: Tokens.labelSize
            wrapMode: Text.Wrap
        }

        ColumnLayout {
            id: dropHint

            anchors.centerIn: parent
            visible: !panel.hasProjects
            width: parent.width - 2 * Tokens.space4
            spacing: Tokens.space1

            Icon {
                Layout.alignment: Qt.AlignHCenter
                glyph: Icons.upload_file
            }

            TextLabel {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Bring your own data")
                font.weight: Tokens.weightSemiBold
            }

            TextLabel {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Station netCDF and IMEDS files. Drop them here or anywhere on the map.")
                color: Tokens.textSecondary
                font.pixelSize: Tokens.labelSize
                wrapMode: Text.Wrap
            }
        }
    }

    Button {
        Layout.fillWidth: true
        variant: Button.Primary
        glyph: Icons.add
        text: panel.addData.text
        enabled: panel.addData.enabled
        onClicked: panel.addData.trigger()
    }
}
