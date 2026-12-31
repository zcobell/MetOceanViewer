// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// A chart (docs/chart-design.md §7.1): the panes of `surface` in a column on one
// time axis, their value labels in one gutter. Its height follows from the
// panes; its user gives it a width and an accessible name.
//
// It is the Details panel's chart unless its user says otherwise, as the
// expanded chart does (§7.2): the inputs below. Whatever they say, the focus,
// the keys, the gutter, the labels' spacings and the turns are the same.
//
// Surface and view work in turns. The view gives the surface its size
// (`room`); the surface answers with a frame, whose labels may ask for a wider
// gutter, which narrows the plots: `room` changes and one more frame comes.
// That settles there, since neither a value label nor the zone's name depends
// on the plots' width.
Item {
    id: view

    required property Chart chart
    // The drawing of `chart` to show: chart.panel or chart.expanded.
    required property ChartSurface surface

    // A heading over the chart names its first pane. Without one every pane has
    // its title, and the zoom pill stands in the first one's title row. With one
    // it stands in the first plot, which keeps lines out of its way, and "Now"
    // goes to the time axis while it is there.
    property bool headingOutside: true
    // The readout is beside the chart: no card in the plots, and the time axis
    // says where the crosshair is.
    property bool readoutOutside: false
    // The wheel alone zooms. Else it scrolls what the chart is in, and zooms
    // with Ctrl.
    property bool wheelZooms: false
    // The height of the chart, time axis and titles included, for one without a
    // heading outside: each pane's title is counted. The first pane has two
    // parts of it and each other one, and none less than it can be read at: more
    // panes than fit scroll, over a time axis that stays. At 0 each pane has a
    // height of its own, and the chart is as high as they are.
    property real sharedHeight: 0
    // The first pane's plot, where each pane has a height of its own.
    property real firstPlotHeight: Tokens.chartHeight
    // An OverviewBrush shows this surface's overview, as wide as the plots.
    property bool hasOverview: false
    // The compared stations' letters stand at their lines' ends, in a column
    // that is kept free right of the plots.
    property bool lettersAtEnds: false
    // Another view shows the chart meanwhile: nothing is drawn here, and no
    // hand and no key here moves the window.
    property bool paused: false
    // How far the time axis still is above its place, where the card around the
    // chart grows with it (CardGrowth.plotsLag): the plots are laid out whole
    // and end there.
    property int lag: 0

    // The height the plots take, once they are where they stay.
    readonly property real plotsHeight: plots.implicitHeight
    // The chart's height without the first plot, where each pane has its own.
    readonly property real restHeight: Tokens.chartAxisHeight + (own.firstPane?.titled ? Tokens.chartPaneTitleHeight : 0) + Math.max(0, panes.count - 1) * (Tokens.chartPaneHeight + Tokens.chartPaneTitleHeight)
    // Where the plots begin, and their width: the same for every pane and the
    // time axis.
    readonly property real plotLeft: own.gutter
    readonly property real plotWidth: view.width - own.gutter - (view.lettersAtEnds ? Tokens.letterColumnWidth : 0)
    // The plots stand where they stay.
    readonly property bool settled: own.settled
    // More panes than fit: they scroll by a drag up or down, by ↑ and ↓, and by
    // the wheel beside the plots.
    readonly property bool panesScroll: scroller.interactive
    readonly property surfaceGeometry room: ({
            widthPx: view.plotWidth,
            devicePixelRatio: DevicePixels.ratioOf(view),
            paneHeightsPx: own.rows.map(row => view.plotHeight(row)),
            timeLabelSpacingPx: view.spacingOf(view.surface.tickSamples.times, timeFont),
            dayLabelSpacingPx: view.spacingOf(view.surface.tickSamples.days, dateFont),
            monthLabelSpacingPx: view.spacingOf(view.surface.tickSamples.months, dateFont),
            minValueSpacingPx: Tokens.chartValueSpacing,
            zoomPillPx: view.headingOutside ? Tokens.chartPillRoom : 0,
            nowLabelPx: Tokens.chartNowRoom,
            observedLinePx: Tokens.chartLineWidth,
            otherLinePx: Tokens.chartSecondaryLineWidth,
            overviewWidthPx: view.hasOverview ? view.plotWidth : 0
        })

    function plotHeight(row: int): real {
        if (view.sharedHeight > 0)
            return row === 0 ? own.firstShare : own.furtherShare;
        return row === 0 ? view.firstPlotHeight : Tokens.chartPaneHeight;
    }

    // Makes `change`, another view of the same data, and the plots' old look
    // fades out over the new one. The value labels are the new ones at once.
    function changeView(change: var) {
        snapshot.over(shownPanes, Qt.rect(own.gutter, 0, view.width - own.gutter, plots.height), Tokens.durationShort, change);
    }
    // Makes `change`, which takes a pane away: the pane fades out, title and
    // labels too.
    function dropPane(change: var) {
        snapshot.over(shownPanes, Qt.rect(0, 0, plots.width, plots.height), Tokens.durationShort * 2 / 3, change);
    }

    // What is under way, a glide or a fling, ends here.
    function stop() {
        gestures.stop();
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
        const needed = DevicePixels.up(widest + Tokens.chartLabelGap, DevicePixels.ratioOf(view));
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

        readonly property bool zoomed: !view.surface.window.atFullSpan
        // The pill has the place of "Now".
        readonly property bool pillInPlot: view.headingOutside && own.zoomed
        // As many as the panel draws, there or not, so that a pane which comes
        // has its height already.
        readonly property list<int> rows: Array.from({
            length: Math.max(view.surface.maxPanelPanes, panes.count)
        }, (_, row) => row)
        // Of `sharedHeight`: what all plots have, one part and the first
        // one's, which takes what is over.
        readonly property real plotsHeight: view.sharedHeight - timeAxis.height - panes.count * Tokens.chartPaneTitleHeight
        readonly property int parts: view.surface.stacked ? Math.max(1, panes.count) : panes.count + 1
        readonly property real furtherShare: Math.max(Tokens.chartSharedPaneMinHeight, Math.floor(own.plotsHeight / own.parts))
        readonly property real firstShare: Math.max(Tokens.chartSharedPaneMinHeight, own.plotsHeight - (panes.count - 1) * own.furtherShare)
        readonly property ChartPane firstPane: panes.count > 0 ? panes.itemAt(0) as ChartPane : null
    }

    LineDebuts {
        id: lineDebuts

        chart: view.chart
    }

    // Lines draw in where someone sees it.
    function beginDebuts() {
        if (own.settled && view.visible && !view.paused)
            lineDebuts.begin();
    }

    ChartKeys {
        id: keys

        chart: view.chart
        surface: view.surface
        plotWidth: view.plotWidth
        panes: scroller
    }

    implicitHeight: column.implicitHeight
    onRoomChanged: view.surface.setGeometry(view.room)
    onPausedChanged: {
        view.stop();
        view.beginDebuts();
    }
    onVisibleChanged: view.beginDebuts()

    // One tab stop: Tab or a press on the plots. The press's focus shows no ring.
    focusPolicy: Qt.TabFocus
    Keys.enabled: !view.paused
    Keys.onPressed: event => {
        event.accepted = keys.press(event.key, event.modifiers);
        if (event.accepted)
            view.stop();
    }

    Accessible.role: Accessible.Chart
    Accessible.focusable: true
    Accessible.description: view.chart.description

    // A surface draws only while someone looks at it: at this view, or at what
    // shows the frames of its surface elsewhere (the expanded chart's legend and
    // overview, which is why that view is transparent under the table, not
    // invisible).
    Binding {
        target: view.surface
        property: "active"
        value: view.visible && !view.paused
    }
    Component.onDestruction: view.surface.active = false

    Connections {
        target: view.chart

        function onContentChanged() {
            own.contentIsNew = true;
        }
        function onDebutsChanged() {
            view.beginDebuts();
        }
    }
    Connections {
        target: view.surface

        function onDrawingChanged() {
            view.fitGutter();
            own.contentIsNew = false;
            own.settled = own.settled || own.gutter === own.framedGutter;
            own.framedGutter = own.gutter;
            view.beginDebuts();
        }
        // Where the user has gone meanwhile, that is what is read out.
        function onAnnounced(text: string) {
            if (view.activeFocus)
                view.Accessible.announce(text);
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
        enabled: !view.paused

        // At least the first pane's height, or what there is to share, so that
        // nothing around it jumps when its series are hidden or not drawn yet.
        Item {
            id: plots

            // The readout card may reach over the time axis.
            z: 1
            implicitWidth: column.width
            implicitHeight: view.sharedHeight > 0 ? view.sharedHeight - timeAxis.height : Math.max(view.firstPlotHeight, stack.implicitHeight)

            // The room there is for them, while the card grows.
            Item {
                id: shownPanes

                width: parent.width
                height: plots.height - Math.max(0, view.lag)
                clip: view.lag > 0

                Flickable {
                    id: scroller

                    // Not for the last bit of a fraction.
                    readonly property bool isShort: stack.implicitHeight > scroller.height + 0.5

                    objectName: "panesScroller"
                    width: plots.width
                    height: plots.height
                    contentWidth: width
                    // Scrolled to its end, the last pane's lowest value label, which
                    // stands half under its plot, is whole.
                    contentHeight: scroller.isShort ? stack.implicitHeight + Tokens.space2 : height
                    clip: scroller.isShort
                    boundsBehavior: Flickable.StopAtBounds
                    interactive: scroller.isShort

                    Column {
                        id: stack

                        width: scroller.width

                        Repeater {
                            id: panes

                            model: view.surface.panes

                            delegate: ChartPane {
                                id: pane

                                required property int index
                                required property bool leadsContent

                                objectName: `pane${index}`
                                width: stack.width
                                surface: view.surface
                                row: index
                                // The heading names the content's first series,
                                // shown or not: no other pane goes without its
                                // own title.
                                titled: !(leadsContent && view.headingOutside)
                                titleWidth: index === 0 && pill.visible && !view.headingOutside ? width - pill.width - Tokens.space3 : width
                                labelsNow: index === 0 && !own.pillInPlot
                                gutter: own.gutter
                                plotWidth: view.plotWidth
                                plotHeight: view.plotHeight(row)
                                lettered: view.lettersAtEnds
                                highlightedLetter: view.chart.highlightedLetter
                                debuts: lineDebuts
                                // A series shown again brings its pane: it
                                // fades into the room that the card makes. On a
                                // new chart the panes are there with it.
                                Component.onCompleted: {
                                    if (!Tokens.motion || view.sharedHeight > 0 || own.contentIsNew || !own.settled)
                                        return;
                                    pane.opacity = 0;
                                    arrival.start();
                                }

                                SequentialAnimation {
                                    id: arrival

                                    // Not a PauseAnimation: that has a timer of
                                    // its own, which does not wait for the
                                    // frames, as the card's growth does.
                                    NumberAnimation {
                                        target: pane
                                        property: "opacity"
                                        to: 0
                                        duration: Tokens.durationShort
                                    }
                                    NumberAnimation {
                                        target: pane
                                        property: "opacity"
                                        to: 1
                                        // Never below 0, not while the two are set.
                                        duration: Math.max(0, Tokens.durationLong - Tokens.durationShort)
                                        easing.type: Tokens.easing
                                    }
                                }
                            }
                        }
                    }

                    ChartGestures {
                        id: gestures

                        objectName: "chartGestures"
                        x: own.gutter
                        width: view.plotWidth
                        height: stack.height
                        chart: view.chart
                        surface: view.surface
                        wheelZooms: view.wheelZooms
                        covered: pill.hovered
                        onPressed: QuietFocus.give(view, Qt.MouseFocusReason)
                    }
                }
            }

            FadingSnapshot {
                id: snapshot

                objectName: "plotsSnapshot"
            }

            // Right of the chart, clear of its focus ring.
            ScrollMark {
                objectName: "panesScrollIndicator"
                anchors.left: parent.right
                anchors.leftMargin: Tokens.space2
                height: parent.height
                visible: scroller.interactive
                size: scroller.visibleArea.heightRatio
                position: scroller.visibleArea.yPosition
                orientation: Qt.Vertical
            }

            TextLabel {
                objectName: "chartNothingShown"
                anchors.centerIn: parent
                visible: own.settled && panes.count === 0
                text: qsTr("Every series is hidden")
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
            }

            // Over the first plot, and there still when the panes scroll.
            Item {
                x: own.gutter
                y: own.firstPane ? own.firstPane.plotArea.y : 0

                ZoomPill {
                    id: pill

                    objectName: "zoomPill"
                    x: view.plotWidth - width
                    // Or in the title row over the plot.
                    y: view.headingOutside ? Tokens.chartPillInset : (Tokens.chartPaneTitleHeight - height) / 2 - parent.y
                    visible: own.zoomed
                    shownWindow: view.surface.window
                    maximumWidth: view.plotWidth
                    onClicked: {
                        view.stop();
                        gestures.showWhole();
                    }
                }

                ReadoutCard {
                    objectName: "readoutCard"
                    visible: !view.readoutOutside && view.surface.cursor.shown
                    // Under the pill, which stays in reach.
                    y: own.zoomed ? Tokens.chartPillRoom : Tokens.chartPillInset
                    surface: view.surface
                    plotWidth: view.plotWidth
                }
            }
        }

        TimeAxis {
            id: timeAxis

            objectName: "timeAxis"
            width: parent.width
            surface: view.surface
            gutter: own.gutter
            plotWidth: view.plotWidth
            labelsNow: own.pillInPlot
            transform: LagsBehind {
                lag: view.lag
            }
            flagsCursor: view.readoutOutside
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
            transform: LagsBehind {
                lag: view.lag
            }
        }
    }

    // Clear of the labels, which stand at the view's edges.
    Item {
        anchors.fill: parent
        anchors.margins: -Tokens.space1

        FocusRing {
            visible: QuietFocus.isRinged(view)
            radius: Tokens.radiusSmall
        }
    }
}
