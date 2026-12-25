// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer
import MetOceanViewer.Design

// The expanded chart (docs/chart-design.md §7.2): `chart` over the window,
// inside its margins, on the chart's `expanded` surface: every pane, the series
// with their values at the left, and the overview under the plots. It is another
// view of the same chart, so the window and what is hidden carry both ways; the
// view it was opened from is to be `paused` while this one is visible.
//
// Its user gives it the title, the subtitle and the glyph (DialogFrame), and
// closes it when the chart has nothing more to show. The content is made when it
// opens and goes when it closes.
//
// The chart has the focus at first, with a ring if what opened this had one.
// Escape takes the keyboard's crosshair away, then closes, and closing gives the
// focus back (ModalHost).
DialogFrame {
    id: dialog

    required property Chart chart

    width: (dialog.parent?.width ?? 0) - 2 * dialog.margins
    height: (dialog.parent?.height ?? 0) - 2 * dialog.margins
    bodyPadding: 0

    QtObject {
        id: own

        property bool openedByKeyboard: false
    }

    // Whether `item` shows that the keyboard has it: a control says so itself,
    // for a chart QuietFocus knows.
    function isRinged(item: Item): bool {
        if (item instanceof T.Control)
            return (item as T.Control).visualFocus;
        return item !== null && QuietFocus.item !== item;
    }

    onAboutToShow: own.openedByKeyboard = dialog.isRinged(dialog.parent.Window.activeFocusItem)
    onOpened: QuietFocus.give((body.item as Body).view, own.openedByKeyboard ? Qt.ShortcutFocusReason : Qt.PopupFocusReason)

    component Body: Item {
        id: content

        readonly property alias view: chartView

        // Of a box in the legend; the chart's own key does it there.
        Keys.onEscapePressed: event => {
            event.accepted = dialog.chart.expanded.clearKeyedCursor();
        }

        ChartLegend {
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.margins: Tokens.space4
            width: Tokens.legendWidth - 2 * Tokens.space4
            chart: dialog.chart
            surface: dialog.chart.expanded
        }

        Rectangle {
            x: Tokens.legendWidth - width
            width: Tokens.outlineWidth
            height: parent.height
            color: Tokens.divider
        }

        // The panes, which scroll where the window is too low for them.
        Flickable {
            id: scroller

            // It is clipped a little outside the chart, whose focus ring is
            // around it.
            readonly property int ringRoom: Tokens.space1 + Tokens.focusRingWidth

            objectName: "expandedScroller"
            anchors.top: parent.top
            anchors.bottom: overview.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.topMargin: Tokens.space5 - scroller.ringRoom
            anchors.bottomMargin: Tokens.space3 - scroller.ringRoom
            anchors.leftMargin: Tokens.legendWidth + Tokens.space5 - scroller.ringRoom
            anchors.rightMargin: Tokens.space5 - scroller.ringRoom
            contentWidth: width
            contentHeight: chartView.implicitHeight + 2 * scroller.ringRoom
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: scroller.contentHeight > scroller.height

            // The wheel zooms and the other keys are the chart's.
            Keys.onUpPressed: scroller.scrollBy(-1)
            Keys.onDownPressed: scroller.scrollBy(1)

            function scrollBy(panes: int) {
                const by = panes * Tokens.chartSharedPaneMinHeight;
                scroller.contentY = Math.max(0, Math.min(scroller.contentY + by, scroller.contentHeight - scroller.height));
            }

            T.ScrollIndicator.vertical: T.ScrollIndicator {
                objectName: "expandedScrollIndicator"
                implicitWidth: Tokens.scrollIndicatorWidth
                padding: 0
                Accessible.ignored: true

                contentItem: Rectangle {
                    implicitWidth: Tokens.scrollIndicatorWidth
                    implicitHeight: Tokens.scrollIndicatorWidth
                    radius: width / 2
                    color: Tokens.textTertiary
                    visible: scroller.interactive
                }
            }

            ChartView {
                id: chartView

                objectName: "expandedChartView"
                x: scroller.ringRoom
                y: scroller.ringRoom
                width: scroller.width - 2 * scroller.ringRoom
                chart: dialog.chart
                surface: dialog.chart.expanded
                headingOutside: false
                readoutOutside: true
                wheelZooms: true
                sharedHeight: scroller.height - 2 * scroller.ringRoom
                overviewWidth: overview.width
                Accessible.name: qsTr("%1 chart").arg(dialog.title)
            }
        }

        OverviewBrush {
            id: overview

            objectName: "overviewBrush"
            x: scroller.x + chartView.x + chartView.plotLeft
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Tokens.space4
            width: chartView.plotWidth
            opacity: chartView.settled ? 1 : 0
            chart: dialog.chart
            surface: dialog.chart.expanded
            onGrabbed: {
                chartView.stop();
                QuietFocus.give(chartView, Qt.MouseFocusReason);
            }
        }
    }

    Loader {
        id: body

        anchors.fill: parent
        active: dialog.visible
        sourceComponent: Body {}
    }
}
