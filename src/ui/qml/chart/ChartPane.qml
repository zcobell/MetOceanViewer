// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// One pane of a chart (docs/chart-design.md §7.1): a title row, if it has one,
// over the plot, with the value labels left of it. From the bottom up the plot
// has the gridlines, then the lines (LineLayer), then what an empty pane says.
// The crosshair and its dots come above them all, on `plotArea`.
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

    // The first pane of the Details panel has its title in the card's units
    // line.
    required property bool titled
    // Left of the plot, the same for every pane.
    required property real gutter
    required property real plotHeight

    // Where the plot is, in the pane.
    readonly property rect plotArea: Qt.rect(pane.gutter, pane.height - pane.plotHeight, pane.width - pane.gutter, pane.plotHeight)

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
        spacing: Tokens.space1 + 1

        Accessible.role: Accessible.StaticText
        Accessible.name: pane.unit === "" ? pane.title : qsTr("%1, %2").arg(pane.title).arg(pane.unit)

        TextLabel {
            text: pane.title
            font.pixelSize: Tokens.captionSize
            font.weight: Tokens.weightSemiBold
            Accessible.ignored: true
        }

        TextLabel {
            text: pane.unit
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            Accessible.ignored: true
        }
    }

    ValueLabels {
        id: labels

        y: pane.plotArea.y
        width: pane.gutter - Tokens.space2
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

    LineLayer {
        objectName: "lines"
        x: pane.plotArea.x
        y: pane.plotArea.y
        width: pane.plotArea.width
        height: pane.plotArea.height
        surface: pane.surface
        pane: pane.row
        lineWidth: Tokens.chartLineWidth
        secondaryLineWidth: Tokens.chartSecondaryLineWidth
        predictedDash: Tokens.predictedDash
        pointSize: Tokens.chartPointSize
        seriesColors: Tokens.seriesColors
        slotColors: Tokens.compareSlots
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
}
