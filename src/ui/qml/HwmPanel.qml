// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The Details card's content for a high-water mark: how far the model is from it
// and the class of that, the two heights, and how the ground lies there. Where
// the model is dry there is no error to tell. Then the way to the scatter plot of
// all marks of its layer.
ColumnLayout {
    id: panel

    required property HwmCard mark
    readonly property bool dry: panel.mark.hwmClass.dry

    // The scatter plot of the mark's layer is wanted.
    signal plotRequested

    // A height with its name, one line to screen readers.
    component Height: ColumnLayout {
        id: height

        required property string label
        // None for a line of words.
        required property string value

        Layout.fillWidth: true
        spacing: Tokens.space1
        Accessible.role: Accessible.StaticText
        Accessible.name: height.value === "" ? height.label : qsTr("%1: %2").arg(height.label).arg(height.value)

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
            note: panel.mark.range
            swatchColor: panel.dry ? "transparent" : Tokens.hwmColor(panel.mark.hwmClass)
        }
        StatTile {
            objectName: "observedTile"
            Layout.fillWidth: true
            Layout.fillHeight: true
            title: qsTr("Observed")
            number: panel.mark.observed
            note: qsTr("from the file")
        }
        StatTile {
            objectName: "modeledTile"
            Layout.fillWidth: true
            Layout.fillHeight: true
            title: qsTr("Modeled")
            number: panel.dry ? qsTr("Dry") : panel.mark.modeled
            note: qsTr("from the file")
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
            label: panel.mark.depth === "" ? qsTr("Ground is above the observed water") : qsTr("Water over the ground, observed")
            value: panel.mark.depth
        }
    }

    Button {
        objectName: "scatterPlotButton"
        glyph: Icons.scatter_plot
        text: qsTr("Scatter plot")
        onClicked: panel.plotRequested()
    }
}
