// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The statistics of a layer of high-water marks, a line each, which a screen
// reader reads whole.
Column {
    id: list

    required property HwmPlotPanel panel

    Repeater {
        model: list.panel.statistics

        delegate: Item {
            id: row

            required property hwmStatistic modelData

            objectName: "statistic"
            width: list.width
            implicitHeight: Tokens.statisticRowHeight
            Accessible.role: Accessible.StaticText
            Accessible.name: qsTr("%1: %2").arg(row.modelData.label).arg(row.modelData.value)

            TextLabel {
                anchors.left: parent.left
                anchors.right: value.left
                anchors.rightMargin: Tokens.space2
                anchors.verticalCenter: parent.verticalCenter
                text: row.modelData.label
                color: Tokens.textSecondary
                font.pixelSize: Tokens.labelSize
                Accessible.ignored: true
            }
            NumberLabel {
                id: value

                objectName: "statisticValue"
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                text: row.modelData.value
                font.pixelSize: Tokens.labelSize
                font.weight: Tokens.weightSemiBold
                Accessible.ignored: true
            }
            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: Tokens.outlineWidth
                color: Tokens.divider
            }
        }
    }
}
