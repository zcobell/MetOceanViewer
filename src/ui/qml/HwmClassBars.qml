// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// How many marks of a scatter plot each class of error has, as bars. Only to
// read: the way from a class to its marks is the legend in the Data panel.
Column {
    id: list

    // The legend's rows (hwmLegendRow) without the dry marks, which are not in
    // the plot.
    readonly property var classes: list.panel.legend.filter(row => !row.hwmClass.dry)
    required property HwmPlotPanel panel

    // So that the bars begin on one line.
    readonly property real rangeWidth: Math.max(0, ...list.classes.map(row => rangeFont.advanceWidth(row.range)))
    readonly property real countWidth: Math.max(0, ...list.classes.map(row => rangeFont.advanceWidth(row.count)))
    readonly property real barRoom: Math.max(0, list.width - Tokens.hwmSwatchSize - list.rangeWidth - list.countWidth - 3 * Tokens.space2)

    FontMetrics {
        id: rangeFont

        font.pixelSize: Tokens.labelSize
        font.features: ({
                "tnum": 1
            })
    }

    Repeater {
        model: list.classes

        delegate: Item {
            id: row

            required property hwmLegendRow modelData

            objectName: "classBar"
            width: list.width
            implicitHeight: Tokens.statisticRowHeight
            Accessible.role: Accessible.StaticText
            Accessible.name: row.modelData.spoken

            HwmSwatch {
                id: swatch

                anchors.verticalCenter: parent.verticalCenter
                hwmClass: row.modelData.hwmClass
            }
            NumberLabel {
                id: range

                anchors.left: swatch.right
                anchors.leftMargin: Tokens.space2
                anchors.verticalCenter: parent.verticalCenter
                text: row.modelData.range
                color: row.modelData.any ? Tokens.textPrimary : Tokens.textSecondary
                font.pixelSize: Tokens.labelSize
                Accessible.ignored: true
            }
            Rectangle {
                id: bar

                objectName: "bar"
                x: swatch.width + list.rangeWidth + 2 * Tokens.space2
                anchors.verticalCenter: parent.verticalCenter
                visible: row.modelData.any
                // One mark among many still has a bar.
                width: Math.max(height, Math.round(list.barRoom * row.modelData.barShare))
                height: Tokens.space2
                radius: height / 2
                color: Tokens.hwmColor(row.modelData.hwmClass)
                border.width: Tokens.outlineWidth
                border.color: Tokens.hwmEdge
            }
            NumberLabel {
                objectName: "classCount"
                x: bar.x + (bar.visible ? bar.width + Tokens.space2 : 0)
                anchors.verticalCenter: parent.verticalCenter
                text: row.modelData.count
                color: Tokens.textSecondary
                font.pixelSize: Tokens.labelSize
                Accessible.ignored: true
            }
        }
    }
}
