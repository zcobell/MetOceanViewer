// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtGraphs

// Two plots stacked on one time axis, as Phase 5's axis groups are
// (docs/chart-design.md §5.6): value ranges of different widths, Qt Graphs'
// labels off or on (`labelsShown`). The probe (test_graphs_facts.cpp)
// compares their plot areas.
Item {
    id: probe

    required property bool labelsShown
    property bool valueAxisVisible: true

    width: 400
    height: 320

    component Plot: GraphsView {
        id: plot

        required property real valueMin
        required property real valueMax
        required property bool labelsShown
        required property bool axisVisible

        marginTop: 4
        marginRight: 8
        marginBottom: 4
        marginLeft: 48
        theme: GraphsTheme {
            backgroundVisible: false
            plotAreaBackgroundVisible: false
            gridVisible: false
        }
        axisX: DateTimeAxis {
            min: new Date(0)
            max: new Date(1000)
            visible: false
            labelsVisible: false
        }
        axisY: ValueAxis {
            min: plot.valueMin
            max: plot.valueMax
            visible: plot.axisVisible
            gridVisible: false
            labelsVisible: plot.labelsShown
        }
    }

    Column {
        Plot {
            objectName: "upper"
            width: probe.width
            height: probe.height / 2
            labelsShown: probe.labelsShown
            axisVisible: probe.valueAxisVisible
            valueMin: 0
            valueMax: 1
        }
        Plot {
            objectName: "lower"
            width: probe.width
            height: probe.height / 2
            labelsShown: probe.labelsShown
            axisVisible: probe.valueAxisVisible
            valueMin: -12500
            valueMax: 12500
        }
    }
}
