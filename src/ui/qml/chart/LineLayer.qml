// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtGraphs
import MetOceanViewer

// The lines and lone points of one pane of a chart, and nothing else: no
// axis, grid, label or crosshair, and no input (docs/chart-design.md §3.2,
// K6). It draws what `surface` shows, by itself, on each of its frames.
//
// This file and src/ui/chart/ are the only ones that know Qt Graphs. A
// renderer that replaces it changes the inside of this file; the properties
// down to `drawnLines` are the interface it must keep. A point lies at the
// pixel of `plotArea` that the surface's ticks and crosshair have for its time
// and value.
Item {
    id: layer

    required property ChartSurface surface
    // The row in surface.panes; -1 draws the surface's overview.
    required property int pane

    // From Tokens, so that the layer reads none itself. A change applies at
    // once, without a new frame.
    required property real lineWidth
    required property real secondaryLineWidth
    required property list<real> predictedDash
    required property real pointSize
    required property list<color> seriesColors
    required property list<color> slotColors

    // What the layer keeps free around the plot.
    property real leftMargin: 0
    property real topMargin: 0
    property real rightMargin: 0
    property real bottomMargin: 0

    // Where the lines are drawn, in the layer's coordinates.
    readonly property rect plotArea: Qt.rect(layer.leftMargin, layer.topMargin, Math.max(0, layer.width - layer.leftMargin - layer.rightMargin), Math.max(0, layer.height - layer.topMargin - layer.bottomMargin))
    // How many lines that is now: a series has one more than its gaps.
    readonly property int drawnLines: feeder.drawnLines

    GraphsLineFeeder {
        id: feeder

        objectName: "feeder"
        surface: layer.surface
        pane: layer.pane
        view: graphs
        style: ({
                lineWidth: layer.lineWidth,
                secondaryLineWidth: layer.secondaryLineWidth,
                predictedDash: layer.predictedDash,
                seriesColors: layer.seriesColors,
                slotColors: layer.slotColors
            })
    }

    GraphsView {
        id: graphs

        objectName: "graphs"
        anchors.fill: parent
        // It would take the left button and the hovers, which are the chart's.
        enabled: false
        marginLeft: layer.leftMargin
        marginTop: layer.topMargin
        marginRight: layer.rightMargin
        marginBottom: layer.bottomMargin
        clipPlotArea: true
        zoomStyle: GraphsView.ZoomStyle.None
        panStyle: GraphsView.PanStyle.None
        zoomAreaEnabled: false
        theme: GraphsTheme {
            backgroundVisible: false
            plotAreaBackgroundVisible: false
            gridVisible: false
        }
        // Fractions of the plot (GraphsLineFeeder). A visible axis would take
        // 60 px of it (P3), and a hidden one still draws its line.
        axisX: ValueAxis {
            min: 0
            max: 1
            visible: false
            lineVisible: false
            labelsVisible: false
        }
        axisY: ValueAxis {
            min: 0
            max: 1
            visible: false
            lineVisible: false
            labelsVisible: false
        }
    }

    Item {
        id: plot

        x: layer.plotArea.x
        y: layer.plotArea.y
        width: layer.plotArea.width
        height: layer.plotArea.height

        Repeater {
            model: feeder.markers

            Rectangle {
                required property real across
                required property real up
                required property color ink

                x: across * plot.width - width / 2
                y: (1 - up) * plot.height - height / 2
                width: layer.pointSize
                height: layer.pointSize
                radius: layer.pointSize / 2
                color: ink
            }
        }
    }
}
