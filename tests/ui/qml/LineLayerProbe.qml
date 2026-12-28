// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// A chart's lines without the rest of ChartView: a LineLayer per pane of the
// panel's surface, one under the other, and the overview's under them. Nothing
// else is drawn, so every pixel that is not the card's color is a line's or a
// marker's
// (tests/ui/line_layer_rig.hpp).
Item {
    id: probe

    required property Chart chart
    property real plotWidth: 440
    // The label gutter left of the plots, and the first plot's top: not on a
    // device pixel at 1.25 and 1.5.
    property real gutter: 40
    property real plotTop: 11
    readonly property ChartSurface surface: probe.chart.panel
    // A change of these alone resizes the layers without a new frame.
    property list<real> paneHeights: [140, 96, 96]
    readonly property real overviewHeight: 64
    // Clicks that came through the layers.
    property int clicks: 0

    component Lines: LineLayer {
        surface: probe.surface
        width: probe.plotWidth
    }

    width: probe.gutter + probe.plotWidth + 8
    height: probe.plotTop + 140 + 96 + 96 + probe.overviewHeight + 4 * 10

    Component.onCompleted: {
        probe.surface.setGeometry({
            widthPx: probe.plotWidth,
            devicePixelRatio: DevicePixels.ratioOf(probe),
            paneHeightsPx: probe.paneHeights,
            timeLabelSpacingPx: 60,
            dayLabelSpacingPx: 60,
            monthLabelSpacingPx: 60,
            minValueSpacingPx: 28,
            overviewWidthPx: probe.plotWidth
        });
        probe.surface.active = true;
    }

    Rectangle {
        anchors.fill: parent
        color: Tokens.surfaceSolid
    }

    MouseArea {
        anchors.fill: parent
        onClicked: ++probe.clicks
    }

    Column {
        x: probe.gutter
        y: probe.plotTop
        spacing: 10

        Repeater {
            model: probe.surface.panes

            Lines {
                required property int index

                objectName: "pane" + index
                pane: index
                height: probe.paneHeights[index]
            }
        }
    }

    Lines {
        objectName: "overview"
        x: probe.gutter
        y: probe.height - height - 10
        overview: true
        height: probe.overviewHeight
    }
}
