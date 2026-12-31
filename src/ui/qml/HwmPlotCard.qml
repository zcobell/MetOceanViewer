// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer
import MetOceanViewer.Design

// The Details card's content for the scatter plot of a layer of high-water
// marks: the plot, the statistics beside it, and how it is plotted.
ColumnLayout {
    id: content

    required property HwmPlotPanel panel
    // The expanded plot is open over it.
    property bool plotExpanded: false
    // What to focus when the card has something to act on.
    readonly property Item mainItem: plot

    signal expandRequested

    spacing: Tokens.space4

    RowLayout {
        Layout.fillWidth: true
        spacing: Tokens.space3

        ScatterPlot {
            id: plot

            objectName: "scatterPlot"
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            panel: content.panel
            surface: content.panel.card
            paused: content.plotExpanded
            onExpandRequested: content.expandRequested()
            Accessible.name: qsTr("Scatter plot of %1").arg(content.panel.title)
        }

        ColumnLayout {
            Layout.preferredWidth: Tokens.statisticsWidth
            Layout.fillWidth: false
            Layout.alignment: Qt.AlignTop
            // The first line stands beside the plot's top.
            Layout.topMargin: Tokens.space4
            spacing: Tokens.space4

            HwmStatistics {
                objectName: "statistics"
                Layout.fillWidth: true
                panel: content.panel
            }
            HwmPlotKeys {
                objectName: "plotKeys"
                Layout.fillWidth: true
                panel: content.panel
            }
        }
    }

    Rectangle {
        Layout.fillWidth: true
        implicitHeight: Tokens.outlineWidth
        color: Tokens.divider
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Tokens.space3

        TextLabel {
            Layout.fillWidth: true
            text: qsTr("Band around the average error")
            // The control carries it.
            Accessible.ignored: true
        }
        HwmBandControl {
            panel: content.panel
        }
    }

    HwmZeroSwitch {
        Layout.fillWidth: true
        panel: content.panel
        text: qsTr("Regression through zero")
    }
}
