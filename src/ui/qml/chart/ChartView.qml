// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The Details panel's chart (docs/chart-design.md §7.1): the panes of
// `surface` in a column on one time axis, their value labels in one gutter.
// Its height follows from the panes; its user gives it a width and an
// accessible name.
//
// Surface and view work in turns. The view gives the surface its size
// (`room`); the surface answers with a frame, whose labels may ask for a wider
// gutter, which narrows the plots: `room` changes and one more frame comes.
// That settles there, since no value label depends on the plots' width.
Item {
    id: view

    required property Chart chart
    // The drawing of `chart` to show: chart.panel.
    required property ChartSurface surface

    // From the view's left edge to the plots.
    property real gutter: 0
    // The next frame is the first of another content.
    property bool contentIsNew: true
    // A frame has come: until then "nothing to show" is not known.
    property bool framed: false

    // The plots' heights, top to bottom: as many as the panel draws
    // (ChartSurface::max_panel_panes).
    readonly property list<real> plotHeights: [Tokens.chartHeight, Tokens.chartPaneHeight, Tokens.chartPaneHeight]
    readonly property surfaceGeometry room: ({
            widthPx: view.width - view.gutter,
            devicePixelRatio: Screen.devicePixelRatio,
            paneHeightsPx: view.plotHeights,
            minTickSpacingPx: view.tickSpacing(),
            minValueSpacingPx: Tokens.chartValueSpacing
        })

    // STAND-IN until the surface takes a spacing per kind of label: one for
    // all, by the kind that the window's scale will bring.
    function tickSpacing(): real {
        const shown = view.surface.window;
        const pxPerDay = (view.width - view.gutter) * 86400000 / (shown.endMs - shown.startMs);
        const widest = format => Math.max(...Array.from({
                length: 12
            }, (_, month) => dayFont.advanceWidth(Qt.locale("en_US").toString(new Date(2000, month, 28), format))));
        const days = widest("MMM d") + Tokens.space4;
        if (14 * pxPerDay < days)
            return widest("MMM yyyy") + Tokens.space4;
        return view.surface.zoneText.includes("/") ? Math.max(days, dayFont.advanceWidth("01:00 UTC−05:00") + Tokens.space4) : days;
    }

    // The gutter holds the widest label of every pane, so that their plots
    // line up. While zoomed it only grows: a pan must not move the plots.
    function measureGutter() {
        let widest = timeAxis.zoneWidth;
        for (let i = 0; i < panes.count; ++i)
            widest = Math.max(widest, (panes.itemAt(i) as ChartPane).widestLabel());
        const needed = Math.ceil(widest) + Tokens.space2;
        const anew = view.contentIsNew || view.surface.window.atFullSpan;
        view.gutter = anew ? needed : Math.max(view.gutter, needed);
        view.contentIsNew = false;
        view.framed = true;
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
            view.contentIsNew = true;
        }
    }
    Connections {
        target: view.surface

        function onDrawingChanged() {
            view.measureGutter();
        }
    }

    FontMetrics {
        id: dayFont

        font.pixelSize: Tokens.captionSize
        font.weight: Tokens.weightSemiBold
    }

    Column {
        id: column

        width: view.width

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

                        objectName: `pane${index}`
                        width: stack.width
                        surface: view.surface
                        row: index
                        titled: index > 0
                        gutter: view.gutter
                        // A pane on its way out has the index -1.
                        plotHeight: view.plotHeights[index] ?? 0
                    }
                }
            }

            TextLabel {
                objectName: "chartNothingShown"
                anchors.centerIn: parent
                visible: view.framed && panes.count === 0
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
            gutter: view.gutter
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
