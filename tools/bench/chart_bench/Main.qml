// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design
import ChartBench

// The benchmark window: the application's chart, or its lines alone, driven
// frame by frame by the controller (main.cpp sets it, sizes the window and
// shows it).
Window {
    id: root

    required property BenchController controller

    title: "chart_bench"
    color: Tokens.surfaceSolid
    visible: false

    // For --interactive, behind the chart: a drag pans it, the wheel zooms.
    Item {
        anchors.fill: parent
        enabled: root.controller.interactive

        DragHandler {
            id: drag

            property real last: 0

            target: null
            onActiveChanged: drag.last = 0
            onActiveTranslationChanged: {
                root.controller.chart.panBy((drag.last - drag.activeTranslation.x) / scene.width);
                drag.last = drag.activeTranslation.x;
            }
        }
        HoverHandler {
            onPointChanged: root.controller.surface.setHover(point.position.x / scene.width)
        }
        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: event => root.controller.chart.zoomAt(event.x / scene.width, Math.pow(0.8, event.angleDelta.y / 120))
        }
    }

    Loader {
        id: scene

        width: root.controller.chartWidth > 0 ? root.controller.chartWidth : root.width
        sourceComponent: root.controller.wholeChart ? whole : lines
    }

    Component {
        id: whole

        ChartView {
            chart: root.controller.chart
            surface: root.controller.surface
            Accessible.name: "Benchmark"
        }
    }

    Component {
        id: lines

        LinesOnly {
            surface: root.controller.surface
            height: root.height
        }
    }

    // Blinks, so that every step has a frame, also one that moves nothing.
    Rectangle {
        anchors.bottom: parent.bottom
        width: 2
        height: 2
        color: Tokens.textSecondary
        opacity: root.controller.blink ? 1 : 0.4
    }
}
