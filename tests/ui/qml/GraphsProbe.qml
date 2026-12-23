// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtGraphs
import MetOceanViewer.Design

// What the Qt Graphs probe (tests/ui/test_graphs_facts.cpp, C1 of
// docs/chart-design.md) drives: one GraphsView set up as Phase 5's chart
// plans it: Qt Graphs draws the lines only (no background, grid or labels
// of its own), a hidden DateTimeAxis maps x, a ValueAxis maps y, and the C++
// side makes its lines from a Component (K6). The lines carry no points
// until the test fills them with replace(). `labelsShown` and `delegated`
// probe the alternative: Qt Graphs' value labels, its own or NumberLabels.
Item {
    id: probe

    // Whether the value axis shows labels, and whether they come from a
    // NumberLabel delegate or are Qt Graphs' own.
    required property bool labelsShown
    required property bool delegated
    // Whether the value axis is visible at all (Qt Graphs reserves room for
    // a visible one's labels and ticks, labels shown or not).
    property bool valueAxisVisible: true
    // What the test makes its lines from, and adds through
    // GraphsView.addSeries.
    readonly property Component lineComponent: line
    // Markers without a pointDelegate (P6).
    readonly property Component scatterComponent: scatter
    readonly property color lineColor: "#0b62d6"
    readonly property color backgroundColor: "#ffffff"

    // A line made in JavaScript with `parent` (null for none): the ownership
    // probe.
    function makeLine(parent: QtObject): LineSeries {
        return line.createObject(parent) as LineSeries;
    }

    width: 400
    height: 240

    Component {
        id: line

        LineSeries {
            color: probe.lineColor
            width: 2
        }
    }

    Component {
        id: scatter

        ScatterSeries {
            color: probe.lineColor
        }
    }

    Component {
        id: numberLabel

        NumberLabel {}
    }

    Rectangle {
        anchors.fill: parent
        color: probe.backgroundColor
    }

    GraphsView {
        objectName: "graphs"
        anchors.fill: parent
        marginTop: 10
        marginRight: 0
        marginBottom: 0
        marginLeft: 0
        zoomStyle: GraphsView.ZoomStyle.None
        panStyle: GraphsView.PanStyle.None
        zoomAreaEnabled: false
        theme: GraphsTheme {
            backgroundVisible: false
            plotAreaBackgroundVisible: false
            gridVisible: false
        }
        // x is milliseconds since the epoch, 0 to 1000; hidden, it only maps
        // x (D67).
        axisX: DateTimeAxis {
            min: new Date(0)
            max: new Date(1000)
            visible: false
            labelsVisible: false
        }
        axisY: ValueAxis {
            min: 0
            max: 10
            visible: probe.valueAxisVisible
            tickInterval: 2
            labelDecimals: 1
            gridVisible: false
            labelsVisible: probe.labelsShown
            labelDelegate: probe.delegated ? numberLabel : null
        }
    }
}
