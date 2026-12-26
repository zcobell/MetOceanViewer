// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The crosshair in one pane, over its plot: the line, and a dot on each series'
// line at the value the readout gives.
Item {
    id: crosshair

    required property ChartSurface surface
    // The row in surface.panes.
    required property int pane

    visible: crosshair.surface.cursor.shown
    Accessible.ignored: true

    Rectangle {
        objectName: "crosshairLine"
        x: DevicePixels.edge(crosshair.surface.cursor.x, width, DevicePixels.ratioOf(crosshair))
        width: DevicePixels.thickness(Tokens.crosshairWidth, DevicePixels.ratioOf(crosshair))
        height: parent.height
        color: Tokens.textTertiary
    }

    Repeater {
        model: crosshair.surface.readout

        delegate: Rectangle {
            required property int swatch
            required property string letter
            required property bool dotShown
            required property int dotPane
            required property real dotX
            required property real dotY

            objectName: "crosshairDot"
            visible: dotShown && dotPane === crosshair.pane
            x: dotX - width / 2
            y: dotY - height / 2
            width: Tokens.crosshairDotSize
            height: Tokens.crosshairDotSize
            radius: Tokens.crosshairDotSize / 2
            color: Tokens.seriesColor(swatch, letter)
            // Told apart from the line it is on.
            border.color: Tokens.surfaceSolid
            border.width: 1
        }
    }
}
