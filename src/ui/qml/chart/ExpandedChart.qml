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
// Chart | Table in the header puts the window's samples in the plots' place
// (ChartTable). The content is made when it opens and goes when it
// closes.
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

    // The statistics of Details, whose time can be the window's here; null shows
    // none.
    property ComparisonCard comparison: null
    property StatListModel stats: null

    // The export button was pressed.
    signal exportRequested
    // "All measures" is wanted.
    signal measuresRequested

    width: (dialog.parent?.width ?? 0) - 2 * dialog.margins
    height: (dialog.parent?.height ?? 0) - 2 * dialog.margins
    bodyPadding: 0
    // Where the Expand button is.
    growsFrom: PopupMotion.TopRight

    QtObject {
        id: own

        property bool openedByKeyboard: false
        // The table in the chart's place. It opens on the chart.
        property bool showsTable: false
    }

    // Wherever the focus is in the dialog, Close included: its own Escape
    // closes it. It does not fire while the export dialog is open: Qt keeps a
    // shortcut from firing under a modal popup. It is not in the Body, because
    // an unloaded Body stays until the event loop's next pass, its bindings
    // dead, out of the window and so under no popup. An enabled shortcut in it
    // would take the Escape meant for the dialog on top.
    Shortcut {
        sequence: "Esc"
        enabled: dialog.opened && dialog.chart.expanded.cursor.keyed
        onActivated: dialog.chart.expanded.clearKeyedCursor()
    }

    // Whoever presses Chart | Table has the focus there.
    function showTable(shown: bool) {
        (made.item as Body).changeView(() => {
            // Under the table nobody would see it.
            dialog.chart.expanded.clearKeyedCursor();
            own.showsTable = shown;
        });
    }
    function showStacked(stacked: bool) {
        (made.item as Body).changeView(() => dialog.chart.expanded.stacked = stacked);
    }

    onAboutToShow: {
        own.showsTable = false;
        own.openedByKeyboard = QuietFocus.isRinged(dialog.parent.Window.activeFocusItem);
    }
    onOpened: QuietFocus.give((made.item as Body).view, own.openedByKeyboard ? Qt.ShortcutFocusReason : Qt.PopupFocusReason)

    headerControls: [
        SegmentedControl {
            objectName: "layoutControl"
            Accessible.name: qsTr("Layout")
            visible: dialog.comparing && !own.showsTable
            model: [qsTr("Overlay"), qsTr("Stacked")]
            currentIndex: dialog.chart.expanded.stacked ? 1 : 0
            onActivated: index => dialog.showStacked(index === 1)
        },
        SegmentedControl {
            objectName: "chartOrTable"
            Accessible.name: qsTr("View")
            model: [qsTr("Chart"), qsTr("Table")]
            currentIndex: own.showsTable ? 1 : 0
            onActivated: index => dialog.showTable(index === 1)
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

        function tableHint(): string {
            const columns = (table.item as ChartTable)?.columnsScroll ? qsTr("↑ ↓ move from time to time, ← → scroll the columns, + − zoom, 0 resets.") : qsTr("↑ ↓ move from time to time, + − zoom, 0 resets.");
            return `${columns} ${qsTr("A dash: no value at that time.")}`;
        }

        // Makes `change`, and the chart or the table that showed fades out over
        // what shows then.
        function changeView(change: var) {
            const shown = content.view;
            snapshot.over(shown, Qt.rect(0, 0, shown.width, shown.height), Tokens.durationShort, change);
        }

        // The one that shows, the chart or the table.
        readonly property Item view: own.showsTable ? table.item as Item : chartView
        readonly property string chartHint: chartView.panesScroll ? qsTr("Drag to pan, wheel to zoom. ← → step the crosshair, ↑ ↓ scroll, 0 resets.") : qsTr("Drag to pan, wheel to zoom. ← → step the crosshair, 0 resets.")

        ChartLegend {
            anchors.top: parent.top
            anchors.bottom: statistics.top
            anchors.left: parent.left
            anchors.margins: Tokens.space4
            width: Tokens.legendWidth - 2 * Tokens.space4
            chart: dialog.chart
            surface: dialog.chart.expanded
            heading: dialog.comparing ? qsTr("Stations") : qsTr("Series")
            hint: own.showsTable ? content.tableHint() : content.chartHint
        }

        Loader {
            id: statistics

            objectName: "statisticsSlot"
            anchors.bottom: parent.bottom
            anchors.bottomMargin: statistics.active ? Tokens.space4 : 0
            anchors.left: parent.left
            anchors.leftMargin: Tokens.space4
            width: Tokens.legendWidth - 2 * Tokens.space4
            height: statistics.active ? statistics.implicitHeight : 0
            active: dialog.comparison !== null && dialog.stats !== null
            sourceComponent: StatisticsSection {
                card: dialog.comparison
                tiles: dialog.stats
                onMeasuresRequested: dialog.measuresRequested()
            }
        }

        Rectangle {
            x: Tokens.legendWidth - width
            width: Tokens.outlineWidth
            height: parent.height
            color: Tokens.divider
        }

        // It stays under the table, unseen and out of reach. Transparent, neither
        // invisible nor `paused`: both make its surface inactive, and an inactive
        // surface draws no frame for the legend and the overview, which show the
        // last one and stand where this view says.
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
            lettersAtEnds: dialog.comparing
            enabled: !own.showsTable
            opacity: own.showsTable ? 0 : 1
            // A window that still runs is held.
            onEnabledChanged: chartView.stop()
            Accessible.name: dialog.chartName
        }

        Loader {
            id: table

            anchors.fill: chartView
            active: own.showsTable
            sourceComponent: ChartTable {
                objectName: "chartTable"
                chart: dialog.chart
                surface: dialog.chart.expanded
                Accessible.name: qsTr("%1, as a table").arg(dialog.chartName)
            }
        }

        FadingSnapshot {
            id: snapshot

            objectName: "viewSnapshot"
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
                QuietFocus.give(content.view, Qt.MouseFocusReason);
            }
        }
    }

    Loader {
        id: made

        anchors.fill: parent
        // And while its picture is taken and fades.
        active: dialog.visible || dialog.motion.picture !== null
        sourceComponent: Body {}
    }
}
