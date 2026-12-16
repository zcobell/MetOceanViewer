// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import ChartBench

// The benchmark window: only the chart (D69's budget is the chart's), driven
// frame by frame by the controller (main.cpp sets it, sizes the window and
// shows it).
Window {
    id: root

    required property BenchController controller

    title: "chart_bench"
    color: "white"
    visible: false

    GraphsChart {
        anchors.fill: parent
        anchors.margins: 12
        source: root.controller.data
        interactive: root.controller.interactive
    }

    // Blinks while a run loads, so frames keep coming until the lines are in.
    Rectangle {
        width: 2
        height: 2
        color: "#eeeeee"
        opacity: root.controller.blink ? 1 : 0.4
    }

    FrameAnimation {
        running: root.controller.animating
        onTriggered: root.controller.advance()
    }
}
