// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The line at now in one pane, over its plot, and its label at the top where
// the pane keeps room for it (surfaceGeometry.nowLabelPx). Else TimeAxis has
// the label.
Item {
    id: nowLine

    required property ChartSurface surface
    // Whether the label stands here.
    required property bool labelled

    visible: nowLine.surface.now.shown
    // The chart's description names the window.
    Accessible.ignored: true

    Rectangle {
        id: line

        objectName: "nowLine"
        x: DevicePixels.edge(nowLine.surface.now.x, width, DevicePixels.ratioOf(nowLine))
        width: DevicePixels.thickness(Tokens.nowLineWidth, DevicePixels.ratioOf(nowLine))
        height: parent.height
        color: Tokens.textSecondary
    }

    TextLabel {
        // Right of the line, or left of it where the plot ends.
        readonly property real after: line.x + line.width + Tokens.space1

        objectName: "nowLabel"
        visible: nowLine.labelled
        x: Math.round(after + width <= nowLine.width ? after : line.x - Tokens.space1 - width)
        height: Tokens.chartNowRoom
        verticalAlignment: Text.AlignVCenter
        text: qsTr("Now")
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
        Accessible.ignored: true
    }
}
