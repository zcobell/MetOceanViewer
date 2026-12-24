// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The Details panel's chart (docs/chart-design.md §7.1): the panes of
// `surface` in a column on one time axis, their value labels in one gutter.
// Its height follows from the panes; its user gives it a width and an
// accessible name. The panel's alone are the panes' heights and the heading
// that stands over the chart (ChartPane.titled); the rest is any chart's.
//
// Surface and view work in turns. The view gives the surface its size
// (`room`); the surface answers with a frame, whose labels may ask for a wider
// gutter, which narrows the plots: `room` changes and one more frame comes.
// That settles there, since neither a value label nor the zone's name depends
// on the plots' width.
Item {
    id: view

    required property Chart chart
    // The drawing of `chart` to show: chart.panel.
    required property ChartSurface surface

    // The plots' width, the same for every pane and the time axis.
    readonly property real plotWidth: view.width - own.gutter
    readonly property surfaceGeometry room: ({
            widthPx: view.plotWidth,
            devicePixelRatio: Screen.devicePixelRatio,
            // As many as the panel draws (ChartSurface::max_panel_panes).
            paneHeightsPx: [0, 1, 2].map(row => view.plotHeight(row)),
            timeLabelSpacingPx: view.spacingOf(view.surface.tickSamples.times, timeFont),
            dayLabelSpacingPx: view.spacingOf(view.surface.tickSamples.days, dateFont),
            monthLabelSpacingPx: view.spacingOf(view.surface.tickSamples.months, dateFont),
            minValueSpacingPx: Tokens.chartValueSpacing
        })

    function plotHeight(row: int): real {
        return row === 0 ? Tokens.chartHeight : Tokens.chartPaneHeight;
    }

    // The room a kind of time label needs: its widest text and a gap.
    function spacingOf(samples: list<string>, metrics: FontMetrics): real {
        return Math.max(...samples.map(text => metrics.advanceWidth(text))) + Tokens.space4;
    }

    // The gutter holds the widest label of every pane, so that their plots
    // line up. While zoomed it only grows: a pan must not move the plots.
    function fitGutter() {
        let widest = timeAxis.zoneWidth;
        for (let i = 0; i < panes.count; ++i)
            widest = Math.max(widest, (panes.itemAt(i) as ChartPane).widestLabel());
        const needed = DevicePixels.up(widest + Tokens.chartLabelGap, Screen.devicePixelRatio);
        const anew = own.contentIsNew || view.surface.window.atFullSpan;
        own.gutter = anew ? needed : Math.max(own.gutter, needed);
    }

    QtObject {
        id: own

        // From the view's left edge to the plots.
        property real gutter: 0
        // The same after the last frame; 0 before the first.
        property real framedGutter: 0
        // The next frame is the first of another content.
        property bool contentIsNew: true
        // A frame has come for the plots as they stand. Until then there is
        // nothing to show, nor is it known that there is nothing.
        property bool settled: false
    }

    implicitHeight: column.implicitHeight
    onRoomChanged: view.surface.setGeometry(view.room)

    Accessible.role: Accessible.Chart
    Accessible.description: view.chart.description

    // A surface draws only while someone looks at it.
    Binding {
        target: view.surface
        property: "active"
        value: view.visible
    }
    Component.onDestruction: view.surface.active = false

    Connections {
        target: view.chart

        function onContentChanged() {
            own.contentIsNew = true;
        }
    }
    Connections {
        target: view.surface

        function onDrawingChanged() {
            view.fitGutter();
            own.contentIsNew = false;
            own.settled = own.settled || own.gutter === own.framedGutter;
            own.framedGutter = own.gutter;
        }
    }

    // The time axis' labels, as TimeAxis draws them: NumberLabels, dates in
    // semibold.
    component LabelMetrics: FontMetrics {
        font.pixelSize: Tokens.captionSize
        font.features: ({
                "tnum": 1
            })
    }

    LabelMetrics {
        id: timeFont
    }

    LabelMetrics {
        id: dateFont

        font.weight: Tokens.weightSemiBold
    }

    Column {
        id: column

        width: view.width
        opacity: own.settled ? 1 : 0

        // At least the first pane's height, so that the card does not jump
        // when its series are hidden or not drawn yet.
        Item {
            implicitWidth: column.width
            implicitHeight: Math.max(Tokens.chartHeight, stack.implicitHeight)

            Column {
                id: stack

                width: parent.width

                Repeater {
                    id: panes

                    model: view.surface.panes

                    delegate: ChartPane {
                        required property int index
                        required property bool leadsContent

                        objectName: `pane${index}`
                        width: stack.width
                        surface: view.surface
                        // A pane on its way out has the index -1, which to
                        // LineLayer is the overview. A row past the last has
                        // no lines.
                        row: index < 0 ? panes.count : index
                        // The card's heading names the content's first
                        // series, shown or not: no other pane goes without
                        // its own title.
                        titled: !leadsContent
                        gutter: own.gutter
                        plotWidth: view.plotWidth
                        plotHeight: view.plotHeight(row)
                    }
                }
            }

            TextLabel {
                objectName: "chartNothingShown"
                anchors.centerIn: parent
                visible: own.settled && panes.count === 0
                text: qsTr("Every series is hidden")
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
            }
        }

        TimeAxis {
            id: timeAxis

            objectName: "timeAxis"
            width: parent.width
            surface: view.surface
            gutter: own.gutter
            plotWidth: view.plotWidth
            // Its name follows the same signal as onDrawingChanged above, in no
            // promised order.
            onZoneWidthChanged: {
                if (own.framedGutter > 0)
                    view.fitGutter();
            }
        }

        // Past the panel's three panes (Q8).
        TextLabel {
            objectName: "omittedPanes"
            width: parent.width
            visible: view.surface.omittedPanes.length > 0
            topPadding: Tokens.space2
            text: qsTr("Not shown here: %1").arg(view.surface.omittedPanes.join(", "))
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            wrapMode: Text.Wrap
        }
    }
}
