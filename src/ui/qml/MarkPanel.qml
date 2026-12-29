// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The Details card's content for a high-water mark (docs/phase6-design.md §4.1):
// how far the model is from it and the class of that, the two heights, and how
// the ground lies there. Where the model is dry there is no error to tell.
ColumnLayout {
    id: panel

    required property MarkCard mark
    readonly property bool dry: panel.mark.markClass.dry

    // A height with its name, one line to screen readers.
    component Height: ColumnLayout {
        id: height

        required property string label
        required property string value

        Layout.fillWidth: true
        spacing: Tokens.space1
        Accessible.role: Accessible.StaticText
        Accessible.name: qsTr("%1: %2").arg(height.label).arg(height.value)

        RowLayout {
            Layout.fillWidth: true
            spacing: Tokens.space2

            TextLabel {
                Layout.fillWidth: true
                text: height.label
                color: Tokens.textSecondary
                Accessible.ignored: true
            }
            NumberLabel {
                text: height.value
                font.weight: Tokens.weightSemiBold
                Accessible.ignored: true
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Tokens.outlineWidth
            color: Tokens.divider
        }
    }

    spacing: Tokens.space4

    RowLayout {
        Layout.fillWidth: true
        uniformCellSizes: true
        spacing: Tokens.space2

        StatTile {
            objectName: "errorTile"
            Layout.fillWidth: true
            Layout.fillHeight: true
            title: qsTr("Error")
            number: panel.dry ? qsTr("None") : panel.mark.error
            time: panel.mark.range
            swatchColor: panel.dry ? "transparent" : Tokens.hwmClasses[panel.mark.markClass.ramp]
        }
        StatTile {
            objectName: "observedTile"
            Layout.fillWidth: true
            Layout.fillHeight: true
            title: qsTr("Observed")
            number: panel.mark.observed
            time: qsTr("from the file")
        }
        StatTile {
            objectName: "modeledTile"
            Layout.fillWidth: true
            Layout.fillHeight: true
            title: qsTr("Modeled")
            number: panel.dry ? qsTr("Dry") : panel.mark.modeled
            time: qsTr("from the file")
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: Tokens.space1

        Height {
            objectName: "ground"
            label: qsTr("Ground")
            value: panel.mark.ground
        }
        Height {
            objectName: "depth"
            label: qsTr("Water over the ground, observed")
            value: panel.mark.depth
        }
    }
}
