// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design
import ChartBench

// The benchmark window: the application's chart, the panel's or the expanded
// one, or its lines alone, driven frame by frame by the controller (main.cpp sets it, sizes the window and
// shows it).
Window {
    id: root

    required property BenchController controller

    title: "chart_bench"
    color: Tokens.surfaceSolid
    visible: false

    Loader {
        width: root.controller.chartWidth > 0 ? root.controller.chartWidth : root.width
        sourceComponent: ({
                chart: whole,
                lines: lines,
                expanded: expanded
            })[root.controller.parts]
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
            chart: root.controller.chart
            interactive: root.controller.interactive
            surface: root.controller.surface
            height: root.height
        }
    }

    Component {
        id: expanded

        Item {
            ExpandedChart {
                title: "Benchmark"
                subtitle: "chart_bench"
                glyph: Icons.waves
                chart: root.controller.chart
                chartName: "Benchmark chart"
                Component.onCompleted: open()
            }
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
