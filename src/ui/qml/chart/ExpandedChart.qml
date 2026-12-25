// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The expanded chart (docs/chart-design.md §7.2): `chart` over the window,
// inside its margins, on the chart's `expanded` surface: every pane, the series
// with their values at the left, and the overview under the plots. It is another
// view of the same chart, so the window and what is hidden carry both ways, and
// the crosshair does not (ChartSurface's `active`). The view it was opened from
// is to be `paused` while this one is visible.
//
// Its user gives it the title, the subtitle, the glyph and what the focus falls
// back to (DialogFrame), opens the export dialog over it when asked to
// (exportRequested), and closes it when the chart has nothing more to show.
// The content is made when it opens and goes when it closes.
//
// The chart has the focus at first, with a ring if what opened this had one.
// Escape takes the keyboard's crosshair away, then closes, and closing gives the
// focus back (ModalHost).
DialogFrame {
    id: dialog

    required property Chart chart
    // The chart's name for screen readers.
    required property string chartName
    // The chart is of compared stations: they can be stacked, a pane for each,
    // or laid over each other (ChartSurface's `stacked`, which outlives this).
    property bool comparing: false
    // There is something to export, or an export to cancel: its button is
    // enabled.
    property bool exportOffered: false

    // The export button was pressed.
    signal exportRequested

    width: (dialog.parent?.width ?? 0) - 2 * dialog.margins
    height: (dialog.parent?.height ?? 0) - 2 * dialog.margins
    bodyPadding: 0

    QtObject {
        id: own

        property bool openedByKeyboard: false
    }

    onAboutToShow: own.openedByKeyboard = QuietFocus.isRinged(dialog.parent.Window.activeFocusItem)
    onOpened: QuietFocus.give((made.item as Body).view, own.openedByKeyboard ? Qt.ShortcutFocusReason : Qt.PopupFocusReason)

    headerControls: [
        SegmentedControl {
            objectName: "layoutControl"
            Accessible.name: qsTr("Layout")
            visible: dialog.comparing
            model: [qsTr("Overlay"), qsTr("Stacked")]
            currentIndex: dialog.chart.expanded.stacked ? 1 : 0
            onActivated: index => dialog.chart.expanded.stacked = index === 1
        },
        IconButton {
            objectName: "expandedExportButton"
            glyph: Icons.download
            text: qsTr("Export data")
            enabled: dialog.exportOffered
            onClicked: dialog.exportRequested()
        }
    ]

    component Body: Item {
        id: content

        readonly property alias view: chartView

        // Wherever the focus is in the dialog, Close included: its own Escape
        // closes it.
        Shortcut {
            sequence: "Esc"
            enabled: dialog.chart.expanded.cursor.keyed
            onActivated: dialog.chart.expanded.clearKeyedCursor()
        }

        ChartLegend {
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.margins: Tokens.space4
            width: Tokens.legendWidth - 2 * Tokens.space4
            chart: dialog.chart
            surface: dialog.chart.expanded
            heading: dialog.comparing ? qsTr("Stations") : qsTr("Series")
            panesScroll: chartView.panesScroll
        }

        Rectangle {
            x: Tokens.legendWidth - width
            width: Tokens.outlineWidth
            height: parent.height
            color: Tokens.divider
        }

        ChartView {
            id: chartView

            objectName: "expandedChartView"
            anchors.top: parent.top
            anchors.bottom: overview.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.topMargin: Tokens.space5
            anchors.bottomMargin: Tokens.space3
            anchors.leftMargin: Tokens.legendWidth + Tokens.space5
            anchors.rightMargin: Tokens.space5
            chart: dialog.chart
            surface: dialog.chart.expanded
            headingOutside: false
            readoutOutside: true
            wheelZooms: true
            sharedHeight: height
            hasOverview: true
            Accessible.name: dialog.chartName
        }

        OverviewBrush {
            id: overview

            objectName: "overviewBrush"
            x: chartView.x + chartView.plotLeft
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
        id: made

        anchors.fill: parent
        active: dialog.visible
        sourceComponent: Body {}
    }
}
