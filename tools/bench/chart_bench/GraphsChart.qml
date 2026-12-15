// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtGraphs
import ChartBench

// The chart as decision 67 has it: Qt Graphs draws the lines (LineSeries) and
// the value axis from data decimated on our side (ChartData.fill, M4 per pixel
// column, refilled with replace() whenever the view or the width changes). Our
// overlays draw what Qt Graphs lacks or gets wrong in 6.11: time ticks and
// labels in the display zone, the grid, the crosshair, cursor-anchored zoom,
// drag pan and the overview brush. Phase 5 designs the real chart; this one
// carries the same per-frame cost.
Item {
    id: chart

    required property ChartData source
    property real firstMs: 0
    property real lastMs: 1
    readonly property real valueMin: -1.6
    readonly property real valueMax: 1.8
    readonly property real valueStep: 0.5
    property bool interactive: false
    property real hoverX: -1 // plot-area x of the crosshair; -1 hides it
    readonly property color textColor: "#5e6570"
    readonly property color gridColor: "#e6e6e6" // opaque: Qt Graphs mis-blends translucent grid colors
    readonly property rect plot: view.plotArea
    readonly property list<LineSeries> lines: [s0, s1, s2, s3, s4]

    // Refills every line for the current view and plot width.
    function refill() {
        if (plot.width <= 0)
            return;
        for (let k = 0; k < lines.length; ++k)
            source.fill(lines[k], k, firstMs, lastMs, Math.ceil(plot.width));
    }

    function setView(first: real, last: real) {
        firstMs = first;
        lastMs = last;
        refill();
    }

    // The view from the handlers: inside the data, at least 30 minutes wide.
    function moveView(first: real, last: real) {
        const span = Math.max(30 * 60e3, Math.min(last - first, source.lastMs - source.firstMs));
        const start = Math.max(source.firstMs, Math.min(first, source.lastMs - span));
        setView(start, start + span);
    }

    function toTime(x: real): real {
        return firstMs + x / plot.width * (lastMs - firstMs);
    }

    onPlotChanged: refill()

    GraphsView {
        id: view

        width: parent.width
        height: parent.height - 56
        marginTop: 8
        marginRight: 12
        marginBottom: 22 // room for our time labels
        theme: GraphsTheme {
            colorScheme: GraphsTheme.ColorScheme.Light
            backgroundVisible: false
            plotAreaBackgroundVisible: false
            gridVisible: false
        }
        axisX: DateTimeAxis {
            min: new Date(chart.firstMs)
            max: new Date(chart.lastMs)
            visible: false
        }
        axisY: ValueAxis {
            min: chart.valueMin
            max: chart.valueMax
            tickInterval: chart.valueStep
        }

        LineSeries {
            id: s0

            color: "#0b62d6"
            width: 2
        }
        LineSeries {
            id: s1

            color: "#d6400b"
            width: 1.6
            strokeStyle: LineSeries.StrokeStyle.DashLine
            dashPattern: [4, 3]
        }
        LineSeries {
            id: s2

            color: "#1a9c5b"
            width: 1.6
        }
        LineSeries {
            id: s3

            color: "#8a3fd1"
            width: 1.6
        }
        LineSeries {
            id: s4

            color: "#b8860b"
            width: 1.6
        }
    }

    Item {
        id: area

        x: chart.plot.x
        y: chart.plot.y
        width: chart.plot.width
        height: chart.plot.height

        // Horizontal grid at the value axis' ticks.
        Repeater {
            model: Math.floor((chart.valueMax - chart.valueMin) / chart.valueStep) + 1

            Rectangle {
                required property int index
                readonly property real value: Math.ceil(chart.valueMin / chart.valueStep) * chart.valueStep + index * chart.valueStep

                y: Math.round((chart.valueMax - value) / (chart.valueMax - chart.valueMin) * area.height)
                z: -1
                width: area.width
                height: 1
                color: chart.gridColor
            }
        }

        // Time ticks on calendar boundaries of the display zone.
        Repeater {
            model: chart.source.seriesCount > 0 ? chart.source.timeTicks(chart.firstMs, chart.lastMs, area.width) : []

            Item {
                id: tick

                required property timeTick modelData

                x: modelData.position

                Rectangle {
                    z: -1
                    width: 1
                    height: area.height
                    color: chart.gridColor
                }
                Text {
                    x: -width / 2
                    y: area.height + 6
                    text: tick.modelData.label
                    textFormat: Text.PlainText
                    color: chart.textColor
                    font.pixelSize: 11
                }
            }
        }

        // Crosshair and readout; the time comes from the view, not the chart.
        Item {
            visible: chart.hoverX >= 0

            Rectangle {
                x: chart.hoverX
                width: 1
                height: area.height
                color: Qt.rgba(0, 0, 0, 0.45)
            }
            Rectangle {
                x: Math.min(chart.hoverX + 10, area.width - width - 4)
                y: 6
                width: readout.implicitWidth + 16
                height: readout.implicitHeight + 10
                radius: 6
                color: "#f0ffffff"
                border.color: Qt.rgba(0, 0, 0, 0.2)

                Text {
                    id: readout

                    x: 8
                    y: 5
                    font.pixelSize: 11
                    color: "#1d2125"
                    textFormat: Text.PlainText
                    text: chart.hoverX < 0 ? "" : new Date(chart.toTime(chart.hoverX)).toISOString().replace("T", " ").slice(0, 16) + " UTC"
                }
            }
        }

        HoverHandler {
            enabled: chart.interactive
            onPointChanged: chart.hoverX = hovered ? point.position.x : -1
        }
        WheelHandler {
            enabled: chart.interactive
            onWheel: event => {
                const factor = Math.pow(1.0015, -event.angleDelta.y);
                const anchor = chart.toTime(point.position.x);
                chart.moveView(anchor - (anchor - chart.firstMs) * factor, anchor + (chart.lastMs - anchor) * factor);
            }
        }
        DragHandler {
            property real startFirst: 0
            property real startLast: 0

            enabled: chart.interactive
            target: null
            onActiveChanged: {
                if (active) {
                    startFirst = chart.firstMs;
                    startLast = chart.lastMs;
                }
            }
            onTranslationChanged: {
                const shift = -translation.x / area.width * (startLast - startFirst);
                chart.moveView(startFirst + shift, startLast + shift);
            }
        }
    }

    // Overview brush: a second GraphsView over the whole record, decimated
    // once per data set and width, with a draggable band for the view.
    Item {
        x: chart.plot.x
        y: chart.height - 50
        width: chart.plot.width
        height: 44

        GraphsView {
            id: mini

            function refill() {
                if (width > 0)
                    chart.source.fill(m0, 0, chart.source.firstMs, chart.source.lastMs, Math.ceil(width));
            }

            anchors.fill: parent
            marginTop: 0
            marginBottom: 0
            marginLeft: 0
            marginRight: 0
            theme: GraphsTheme {
                colorScheme: GraphsTheme.ColorScheme.Light
                backgroundVisible: false
                plotAreaBackgroundVisible: false
                gridVisible: false
            }
            axisX: DateTimeAxis {
                min: new Date(chart.source.firstMs)
                max: new Date(chart.source.lastMs)
                visible: false
            }
            axisY: ValueAxis {
                min: chart.valueMin
                max: chart.valueMax
                visible: false
            }
            onWidthChanged: refill()

            LineSeries {
                id: m0

                color: "#0b62d6"
                width: 1
            }

            Connections {
                function onChanged() {
                    mini.refill();
                }

                target: chart.source
            }
        }
        Rectangle {
            anchors.fill: parent
            color: "transparent"
            border.color: Qt.rgba(0, 0, 0, 0.2)
        }
        Rectangle {
            id: band

            readonly property real full: chart.source.lastMs - chart.source.firstMs

            x: (chart.firstMs - chart.source.firstMs) / full * parent.width
            width: Math.max(3, (chart.lastMs - chart.firstMs) / full * parent.width)
            height: parent.height
            color: Qt.rgba(0.04, 0.38, 0.84, 0.18)
            border.color: "#0b62d6"

            DragHandler {
                property real startFirst: 0
                property real startLast: 0

                enabled: chart.interactive
                target: null
                onActiveChanged: {
                    if (active) {
                        startFirst = chart.firstMs;
                        startLast = chart.lastMs;
                    }
                }
                onTranslationChanged: {
                    const shift = translation.x / band.parent.width * band.full;
                    chart.moveView(startFirst + shift, startLast + shift);
                }
            }
        }
    }
}
