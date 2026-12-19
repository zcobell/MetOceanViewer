// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// What the Details panel's chart slot loads until Phase 5's chart
// (docs/gui-design.md §1.3): the chart's place, with the chart's required
// properties, which it does not use yet.
Rectangle {
    id: placeholder

    // The series to draw (Details.series).
    required property SeriesListModel series
    // The display zone's name and the unit system's row (Query).
    required property string displayZone
    required property int unitSystem

    implicitHeight: Tokens.chartHeight
    radius: Tokens.radiusMedium
    color: "transparent"
    border.color: Tokens.divider
    border.width: Tokens.outlineWidth

    Column {
        anchors.fill: parent
        anchors.margins: Tokens.space5
        spacing: (height - 4 * Tokens.outlineWidth) / 3

        Repeater {
            model: 4

            delegate: Rectangle {
                width: parent.width
                height: Tokens.outlineWidth
                color: Tokens.gridLine
            }
        }
    }

    TextLabel {
        anchors.centerIn: parent
        text: qsTr("The chart comes in a later version")
        color: Tokens.textTertiary
        font.pixelSize: Tokens.captionSize
    }
}
