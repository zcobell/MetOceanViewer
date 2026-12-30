// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer

// The chart's types as QML sees them (src/ui/qml_types/chart_types.hpp): the
// two objects, their models with every role a delegate reads, the values of a
// frame, and the geometry written as a JavaScript object.
Item {
    id: probe

    required property Chart chart
    readonly property ChartSurface surface: probe.chart.panel
    readonly property ChartSurface expanded: probe.chart.expanded
    readonly property chartWindow shownWindow: probe.surface.window
    readonly property bool atFullSpan: probe.shownWindow.atFullSpan
    readonly property string windowText: probe.shownWindow.text
    readonly property chartCursor cursor: probe.surface.cursor
    readonly property string timeText: probe.cursor.timeText
    readonly property nowMark now: probe.surface.now
    readonly property bool nowShown: probe.now.shown
    readonly property timeLabelSamples tickSamples: probe.surface.tickSamples
    readonly property string sampleText: probe.tickSamples.times[0] + "|" + probe.tickSamples.days[0] + "|" + probe.tickSamples.months[0]
    readonly property list<string> omittedPanes: probe.surface.omittedPanes
    readonly property string zoneText: probe.surface.zoneText
    readonly property string description: probe.chart.description
    property string paneText: ""
    property int valueLabels: 0
    property string timeLabels: ""
    property string readoutText: ""
    readonly property int letterCount: letters.count
    readonly property list<int> linePatterns: [LinePattern.Solid, LinePattern.ShortDashes, LinePattern.LongDashes, LinePattern.Dotted]
    readonly property list<int> lineStyles: [LineStyle.Solid, LineStyle.LongDashes, LineStyle.Dotted]
    // Of the views nested in the first pane's delegate.
    property int nestedTicks: -1
    property int nestedValues: -1
    property int nestedReadout: -1

    function layOut(plotWidth: real, plotHeight: real) {
        probe.surface.setGeometry({
            widthPx: plotWidth,
            devicePixelRatio: 2,
            paneHeightsPx: [plotHeight, 96],
            timeLabelSpacingPx: 60,
            dayLabelSpacingPx: 60,
            monthLabelSpacingPx: 60,
            minValueSpacingPx: 28
        });
        probe.surface.stacked = false;
        probe.surface.active = true;
    }

    // Reads the frame as the chart's items will.
    function readFrame() {
        const pane = panes.itemAt(0) as PaneProbe;
        probe.paneText = pane.title + "|" + pane.unit + "|" + pane.emptyText;
        probe.valueLabels = pane.valueLabels;
        probe.nestedTicks = pane.timeGridlines;
        probe.nestedValues = pane.valueLabels;
        probe.nestedReadout = pane.dots;
        let labels = [];
        for (let i = 0; i < times.count; ++i)
            labels.push((times.itemAt(i) as TimeProbe).label);
        probe.timeLabels = labels.join("|");
        const row = readout.itemAt(0) as ReadoutProbe;
        probe.readoutText = row.label + "|" + row.valueText + "|" + (row.valueState === ReadoutListModel.Value) + "|" + row.dotShown;
    }

    component TimeProbe: Item {
        required x
        required property string label
        required property bool namesDate
    }

    component ValueProbe: Item {
        required y
        required property string label
        required property bool zeroLine
    }

    // As the chart's panes: each has its own gridlines and dots, so its
    // delegate holds views of the surface's other models.
    component PaneProbe: Item {
        id: pane

        required property ChartSurface surface
        required property string title
        required property string unit
        required property bool leadsContent
        required property ValueTickListModel valueTicks
        required property string emptyText
        readonly property int valueLabels: values.count
        readonly property int timeGridlines: gridlines.count
        readonly property int dots: crosshairDots.count

        Repeater {
            id: values

            model: pane.valueTicks

            ValueProbe {}
        }

        Repeater {
            id: gridlines

            model: pane.surface.ticks

            TimeProbe {}
        }

        Repeater {
            id: crosshairDots

            model: pane.surface.readout

            ReadoutProbe {}
        }
    }

    component LetterProbe: Item {
        required property int pane
        required property chartColor seriesColor
        required property real discY
        required property bool leaderShown
        required property real leaderX
        required property real leaderY
    }

    component ReadoutProbe: Item {
        required property string label
        required property chartColor seriesColor
        required property int linePattern
        required property bool seriesVisible
        required property bool drawn
        required property int valueState
        required property string valueText
        required property bool dotShown
        required property int dotPane
        required property real dotX
        required property real dotY
    }

    width: 10
    height: 10

    Repeater {
        id: times

        model: probe.surface.ticks

        TimeProbe {}
    }

    Repeater {
        id: panes

        model: probe.surface.panes

        PaneProbe {
            surface: probe.surface
        }
    }

    Repeater {
        id: letters

        model: probe.surface.letters

        LetterProbe {}
    }

    Repeater {
        id: readout

        model: probe.surface.readout

        ReadoutProbe {}
    }
}
