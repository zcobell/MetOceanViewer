// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// One pane of a chart (docs/chart-design.md §7.1): a title row, if it has one,
// over the plot, with the value labels left of it. From the bottom up the plot
// has the gridlines, the line at now, the lines (LineLayer), then what an empty
// pane says, and the crosshair above them all.
//
// The model's roles (PaneListModel) are the required properties of its
// delegate, ChartView's.
Item {
    id: pane

    required property ChartSurface surface
    // The row in surface.panes.
    required property int row
    required property string title
    required property string unit
    required property string emptyText
    required property ValueTickListModel valueTicks

    // Not where a heading over the chart already names the pane.
    required property bool titled
    // The title row's room for the texts.
    required property real titleWidth
    // Whether the label "Now" stands at the top of the plot.
    required property bool labelsNow
    // Left of the plot, and the plot's width: the same for every pane.
    required property real gutter
    required property real plotWidth
    required property real plotHeight
    // The compared stations' letters stand right of the plot.
    required property bool lettered
    // LineLayer.highlightedLetter.
    required property string highlightedLetter
    // LineLayer.debuts.
    required property LineDebuts debuts

    // Where the plot is, in the pane.
    readonly property rect plotArea: Qt.rect(pane.gutter, pane.height - pane.plotHeight, pane.plotWidth, pane.plotHeight)

    // What the value labels ask of the gutter (ValueLabels.widest).
    function widestLabel(): real {
        return labels.widest();
    }

    implicitHeight: pane.plotHeight + (pane.titled ? Tokens.chartPaneTitleHeight : 0)

    Row {
        id: heading

        objectName: "paneTitle"
        visible: pane.titled
        // The texts stand near their plot, not midway to the pane above.
        y: pane.plotArea.y - height - Tokens.space2
        spacing: Tokens.space1

        Accessible.role: Accessible.StaticText
        Accessible.name: pane.unit === "" ? pane.title : qsTr("%1, %2").arg(pane.title).arg(pane.unit)

        // A file's name for a series can be of any length: the unit stays.
        TextLabel {
            width: Math.min(implicitWidth, pane.titleWidth - unitText.implicitWidth - heading.spacing)
            text: pane.title
            font.pixelSize: Tokens.captionSize
            font.weight: Tokens.weightSemiBold
            Accessible.ignored: true
        }

        TextLabel {
            id: unitText

            text: pane.unit
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            Accessible.ignored: true
        }
    }

    ValueLabels {
        id: labels

        y: pane.plotArea.y
        width: pane.gutter - Tokens.chartLabelGap
        height: pane.plotHeight
        valueTicks: pane.valueTicks
    }

    GridLines {
        x: pane.plotArea.x
        y: pane.plotArea.y
        width: pane.plotArea.width
        height: pane.plotArea.height
        valueTicks: pane.valueTicks
    }

    NowLine {
        x: pane.plotArea.x
        y: pane.plotArea.y
        width: pane.plotArea.width
        height: pane.plotArea.height
        surface: pane.surface
        labelled: pane.labelsNow
    }

    LineLayer {
        objectName: "lines"
        x: pane.plotArea.x
        y: pane.plotArea.y
        width: pane.plotArea.width
        height: pane.plotArea.height
        surface: pane.surface
        pane: pane.row
        highlightedLetter: pane.highlightedLetter
        debuts: pane.debuts
    }

    Loader {
        x: pane.plotArea.x
        y: pane.plotArea.y
        width: pane.plotArea.width
        height: pane.plotArea.height
        active: pane.lettered
        sourceComponent: LetterColumn {
            surface: pane.surface
            pane: pane.row
        }
    }

    TextLabel {
        objectName: "paneEmptyText"
        visible: pane.emptyText !== ""
        x: pane.plotArea.x
        y: pane.plotArea.y + Math.round((pane.plotHeight - height) / 2)
        width: pane.plotArea.width
        horizontalAlignment: Text.AlignHCenter
        text: pane.emptyText
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
    }

    Crosshair {
        x: pane.plotArea.x
        y: pane.plotArea.y
        width: pane.plotArea.width
        height: pane.plotArea.height
        surface: pane.surface
        pane: pane.row
    }
}
