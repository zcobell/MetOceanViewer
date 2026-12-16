// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtGraphs
import ChartBench

// The chart as decision 67 has it: Qt Graphs draws the lines (LineSeries) and
// the value axis from data decimated on our side (ChartData: M4 per device
// pixel column, each run of a series its own line from a pool, refilled with
// replace() when the view or the width changes). Our overlays draw what Qt
// Graphs lacks or gets wrong in 6.11: time ticks and labels in the display
// zone, the grid, the crosshair, cursor-anchored zoom, drag pan and the
// overview brush. The view arrives as one value (ChartData.view), so the
// bindings on it run once per frame. Phase 5 designs the real chart; this
// one carries the same per-frame cost.
Item {
    id: chart

    required property ChartData source
    property bool interactive: false
    readonly property chartView view: source.view
    readonly property real valueMin: -1.6
    readonly property real valueMax: 1.8
    readonly property real valueStep: 0.5
    readonly property color textColor: "#5e6570"
    readonly property color gridColor: "#e6e6e6" // opaque: Qt Graphs mis-blends translucent grid colors
    readonly property list<color> lineColors: ["#0b62d6", "#d6400b", "#1a9c5b", "#8a3fd1", "#b8860b"]
    readonly property rect plot: graphs.plotArea
    readonly property real devicePixelRatio: Screen.devicePixelRatio

    function updatePlot() {
        source.setPlot(plot.width, devicePixelRatio);
    }

    function toTime(x: real): real {
        return chart.view.firstMs + x / plot.width * (chart.view.lastMs - chart.view.firstMs);
    }

    onPlotChanged: updatePlot()
    onDevicePixelRatioChanged: updatePlot()

    // A line of the pool: one per run of a series. Series 1 is dashed.
    Component {
        id: lineComponent

        LineSeries {}
    }

    Connections {
        function onLinesNeeded(index: int, count: int) {
            for (let i = 0; i < count; ++i) {
                const line = lineComponent.createObject(graphs, {
                    color: chart.lineColors[index],
                    width: index === 0 ? 2 : 1.6
                }) as LineSeries;
                if (index === 1) {
                    line.strokeStyle = LineSeries.StrokeStyle.DashLine;
                    line.dashPattern = [4, 3];
                }
                graphs.addSeries(line);
                chart.source.adopt(index, line);
            }
        }

        target: chart.source
    }

    GraphsView {
        id: graphs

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
            min: new Date(chart.view.firstMs)
            max: new Date(chart.view.lastMs)
            visible: false
        }
        axisY: ValueAxis {
            min: chart.valueMin
            max: chart.valueMax
            tickInterval: chart.valueStep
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
            model: chart.source.overlaysVisible ? Math.floor((chart.valueMax - chart.valueMin) / chart.valueStep) + 1 : 0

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

        // Time ticks on calendar boundaries of the display zone; the model
        // changes in place, so the delegates stay.
        Repeater {
            model: chart.source.ticks

            Item {
                id: tick

                required property real position
                required property string label

                x: position

                Rectangle {
                    z: -1
                    width: 1
                    height: area.height
                    color: chart.gridColor
                }
                Text {
                    x: -width / 2
                    y: area.height + 6
                    text: tick.label
                    textFormat: Text.PlainText
                    color: chart.textColor
                    font.pixelSize: 11
                }
            }
        }

        // Crosshair and readout; the time comes from the view, not the chart.
        Item {
            id: crosshair

            readonly property real x0: chart.view.hoverFraction * area.width

            visible: chart.source.overlaysVisible && chart.view.hovering

            Rectangle {
                x: crosshair.x0
                width: 1
                height: area.height
                color: Qt.rgba(0, 0, 0, 0.45)
            }
            Rectangle {
                x: Math.min(crosshair.x0 + 10, area.width - width - 4)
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
                    text: crosshair.visible ? new Date(chart.toTime(crosshair.x0)).toISOString().replace("T", " ").slice(0, 16) + " UTC" : ""
                }
            }
        }

        HoverHandler {
            enabled: chart.interactive
            onPointChanged: chart.source.setHover(hovered, point.position.x / area.width)
        }
        WheelHandler {
            enabled: chart.interactive
            onWheel: event => {
                const factor = Math.pow(1.0015, -event.angleDelta.y);
                const anchor = chart.toTime(point.position.x);
                chart.source.moveView(anchor - (anchor - chart.view.firstMs) * factor, anchor + (chart.view.lastMs - anchor) * factor);
            }
        }
        DragHandler {
            property real startFirst: 0
            property real startLast: 0

            enabled: chart.interactive
            target: null
            onActiveChanged: {
                if (active) {
                    startFirst = chart.view.firstMs;
                    startLast = chart.view.lastMs;
                }
            }
            onTranslationChanged: {
                const shift = -translation.x / area.width * (startLast - startFirst);
                chart.source.moveView(startFirst + shift, startLast + shift);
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
        visible: chart.source.overlaysVisible

        GraphsView {
            id: mini

            function refill() {
                if (width > 0)
                    chart.source.fillOverview(m0, width);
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
                min: new Date(chart.source.dataFirstMs)
                max: new Date(chart.source.dataLastMs)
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
                function onDataChanged() {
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

            readonly property real full: chart.source.dataLastMs - chart.source.dataFirstMs

            x: (chart.view.firstMs - chart.source.dataFirstMs) / full * parent.width
            width: Math.max(3, (chart.view.lastMs - chart.view.firstMs) / full * parent.width)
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
                        startFirst = chart.view.firstMs;
                        startLast = chart.view.lastMs;
                    }
                }
                onTranslationChanged: {
                    const shift = translation.x / band.parent.width * band.full;
                    chart.source.moveView(startFirst + shift, startLast + shift);
                }
            }
        }
    }
}
