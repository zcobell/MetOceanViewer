// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The Details panel's content (docs/gui-design.md §4.4, §4.7), in the
// DetailsFrame under the station's header. One part shows per
// Details.kind:
// - Loading: what is fetched, its progress and Cancel, over the tiles'
//   places;
// - Ready: the comparison of runs with a gauge (ComparisonBlock), whose table
//   is in the place of the stat tiles, else those; the chart's title and the
//   series (each a chip that shows or hides it), the chart and the footer
//   (count, interval, fetch age). While newer data are fetched all this stays,
//   and the footer has the progress and Cancel in its place; when none come, a
//   line on top says why;
// - any other kind: its message, with Retry after a failure, a stall or a
//   cancel.
// The parts are shown and hidden in one column, not stacked, so the panel
// is as tall as the part it shows.
//
// The chart (ChartView) is made with the data and goes with them, so it
// never shows without a content. Under its title is the units line (UnitsField).
// Enter on the chart asks for the expanded one (expandRequested).
//
// A part that goes may have the focus: the frame then gives it to `mainItem`,
// so that a fetch takes it from the chart to Cancel, and back when it lands.
ColumnLayout {
    id: panel

    required property Details details
    required property DisplaySetting display
    // The chart's name for screen readers.
    required property string chartName

    // The runs and gauges that are compared; null compares none.
    property ComparisonCard comparison: null
    // From the panel's top to where the card can end at the lowest: the table
    // is short where the chart would else not stand whole above that.
    property real roomBelow: Number.POSITIVE_INFINITY

    // The expanded chart is open: this one waits.
    property bool chartExpanded: false
    // What stands under the plots is this far above its place (CardGrowth).
    property int lag: 0
    // The height of the plots; 0 without a chart.
    readonly property real plotsHeight: own.chart?.plotsHeight ?? 0

    // A series whose pane goes with it takes it away gently. Any other comes and
    // goes at once.
    function showSeries(index: int, shown: bool) {
        const change = () => panel.details.series.setVisible(index, shown);
        if (own.chart && !shown && panel.details.chart.panel.paneGoesWith(index))
            own.chart.dropPane(change);
        else
            change();
    }

    QtObject {
        id: own

        readonly property ChartView chart: panel.ready ? chartSlot.item as ChartView : null
        readonly property ComparisonBlock block: blockSlot.item as ComparisonBlock

        // The runs' table and the whole chart are to be seen without a scroll.
        // Where the card is too low the table has its short form, and then the
        // chart is as high as what is left, unless that is too low to read.
        readonly property bool low: own.block !== null && own.plotRoom(own.block.wholeHeight, Tokens.space4) < Tokens.chartHeight
        readonly property real firstPlotHeight: {
            const room = own.low ? own.plotRoom(own.block.lowHeight, Tokens.space3) : Tokens.chartHeight;
            return room < Tokens.chartLowHeight ? Tokens.chartHeight : Math.min(room, Tokens.chartHeight);
        }

        // What the first plot can have under a block of `blockHeight`.
        function plotRoom(blockHeight: real, spacing: real): real {
            const above = notRefreshed.visible ? notRefreshed.implicitHeight + spacing : 0;
            return Math.floor(panel.roomBelow - above - blockHeight - chartHeading.implicitHeight - 2 * spacing - (own.chart?.restHeight ?? Tokens.chartAxisHeight));
        }
    }

    readonly property bool loading: panel.details.kind === Details.Loading
    readonly property bool ready: panel.details.hasChart
    // The one item to act on in the part that shows; null in a message without
    // Retry.
    readonly property Item mainItem: panel.loading ? cancelButton : panel.ready ? chartSlot.item as Item : panel.details.canRetry ? retryButton : null

    // Settings is wanted at `section`.
    signal settingsRequested(string section)
    // The expanded chart is wanted.
    signal expandRequested
    // "All measures" is wanted.
    signal measuresRequested

    spacing: own.low ? Tokens.space3 : Tokens.space4

    component SeriesChip: Chip {
        property bool inTable: false
    }

    // ---- Loading -----------------------------------------------------------

    Rectangle {
        objectName: "detailsLoading"
        visible: panel.loading
        Layout.fillWidth: true
        implicitHeight: loadingColumn.implicitHeight + 2 * Tokens.space4
        radius: Tokens.radiusMedium
        color: Tokens.surfaceSunken

        ColumnLayout {
            id: loadingColumn

            anchors.fill: parent
            anchors.margins: Tokens.space4
            spacing: Tokens.space2

            RowLayout {
                Layout.fillWidth: true
                spacing: Tokens.space2

                TextLabel {
                    Layout.fillWidth: true
                    text: panel.details.loadingTitle
                    font.weight: Tokens.weightSemiBold
                }

                Button {
                    id: cancelButton

                    objectName: "detailsCancelButton"
                    variant: Button.Quiet
                    text: qsTr("Cancel")
                    onClicked: panel.details.cancel()
                }
            }

            ProgressBar {
                objectName: "detailsProgress"
                Layout.fillWidth: true
                indeterminate: !panel.details.progressKnown
                value: panel.details.progressFraction
                label: panel.details.progressText
            }

            NumberLabel {
                objectName: "detailsProgressText"
                Layout.fillWidth: true
                text: panel.details.progressText
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
            }
        }
    }

    // The tiles' places while loading.
    RowLayout {
        visible: panel.loading
        Layout.fillWidth: true
        spacing: Tokens.space2

        Repeater {
            model: 3

            delegate: Rectangle {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                implicitHeight: Tokens.statTileHeight
                radius: Tokens.radiusMedium
                color: Tokens.surfaceSunken
            }
        }
    }

    // ---- A message: every kind but Loading and Ready -----------------------

    ColumnLayout {
        objectName: "detailsMessage"
        visible: !panel.loading && !panel.ready
        Layout.fillWidth: true
        spacing: Tokens.space2

        RowLayout {
            Layout.fillWidth: true
            spacing: Tokens.space2

            SeverityIcon {
                severity: panel.details.severity
            }

            TextLabel {
                objectName: "detailsMessageTitle"
                Layout.fillWidth: true
                text: panel.details.messageTitle
                font.weight: Tokens.weightSemiBold
                wrapMode: Text.Wrap
            }
        }

        TextLabel {
            Layout.fillWidth: true
            visible: text !== ""
            text: panel.details.messageBody
            color: Tokens.textSecondary
            wrapMode: Text.Wrap
        }

        // The technical account (the window, the host, the reason), for
        // whoever asks: collapsed under the message, and again for each new
        // message.
        Button {
            id: disclosure

            objectName: "detailsDisclosure"
            variant: Button.Quiet
            visible: panel.details.messageDetails !== ""
            glyph: disclosure.checked ? Icons.expand_more : Icons.chevron_right
            text: qsTr("Details")
            checkable: true
            Accessible.checkable: true
            Accessible.checked: disclosure.checked

            Connections {
                target: panel.details

                function onStateChanged() {
                    disclosure.checked = false;
                }
            }
        }

        TextLabel {
            objectName: "detailsAccount"
            Layout.fillWidth: true
            visible: disclosure.checked && text !== ""
            text: panel.details.messageDetails
            color: Tokens.textTertiary
            font.pixelSize: Tokens.captionSize
            wrapMode: Text.Wrap
        }

        Button {
            id: retryButton

            objectName: "detailsRetryButton"
            visible: panel.details.canRetry
            glyph: panel.details.kind === Details.HeldBack ? Icons.download : Icons.refresh
            text: panel.details.kind === Details.HeldBack ? qsTr("Load") : qsTr("Retry")
            onClicked: panel.details.retry()
        }
    }

    // ---- Ready -------------------------------------------------------------

    // On top, where a small window shows it without a scroll.
    RowLayout {
        id: notRefreshed

        visible: panel.ready && panel.details.notRefreshed !== ""
        Layout.fillWidth: true
        spacing: Tokens.space2

        SeverityIcon {
            Layout.alignment: Qt.AlignTop
            severity: panel.details.severity
            size: Tokens.iconSize - 4
        }

        TextLabel {
            objectName: "detailsNotRefreshed"
            Layout.fillWidth: true
            text: panel.details.notRefreshed
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            wrapMode: Text.WordWrap
            onTextChanged: {
                if (text !== "")
                    panel.Accessible.announce(text);
            }
        }
    }

    Loader {
        id: blockSlot

        objectName: "comparisonSlot"
        active: panel.ready && (panel.comparison?.shown ?? false)
        visible: active
        Layout.fillWidth: true
        sourceComponent: ComparisonBlock {
            objectName: "comparisonBlock"
            card: panel.comparison
            low: own.low
            onMeasuresRequested: panel.measuresRequested()
            onLineToggled: (index, shown) => panel.showSeries(index, shown)
        }
    }

    // The comparison's table says it itself.
    TextLabel {
        objectName: "detailsStatsTime"
        visible: stats.visible && text !== ""
        Layout.fillWidth: true
        text: panel.comparison?.timeText ?? ""
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
    }

    RowLayout {
        id: stats

        objectName: "detailsStats"
        // A row that empties keeps its height. The comparison's table has the
        // gauge's highest values itself.
        visible: panel.ready && tiles.count > 0 && !(panel.comparison?.hasRuns ?? false)
        Layout.fillWidth: true
        spacing: Tokens.space2

        Repeater {
            id: tiles

            model: panel.comparison?.tiles ?? panel.details.stats

            delegate: StatTile {
                id: tile

                required property string label
                required property string value
                required property string when
                required property chartColor seriesColor

                Layout.fillWidth: true
                // As high as the one beside it whose time takes two lines.
                Layout.fillHeight: true
                Layout.preferredWidth: 1
                title: tile.label
                number: tile.value
                note: tile.when
                swatchColor: Tokens.seriesColor(tile.seriesColor)
            }
        }
    }

    GridLayout {
        id: chartHeading

        // The chips go under the title where they have no room beside it.
        readonly property bool stacked: titles.implicitWidth + chartHeading.columnSpacing + chips.inOneRow > chartHeading.width

        visible: panel.ready
        Layout.fillWidth: true
        columns: chartHeading.stacked ? 1 : 2
        columnSpacing: Tokens.space2
        rowSpacing: Tokens.space2

        ColumnLayout {
            id: titles

            Layout.fillWidth: true
            spacing: 0

            TextLabel {
                objectName: "detailsSeriesTitle"
                Layout.fillWidth: true
                text: panel.details.seriesTitle
                font.weight: Tokens.weightSemiBold
            }

            UnitsField {
                objectName: "unitsButton"
                displaySetting: panel.display
                text: panel.details.unitLine
                chartZone: panel.details.chart.panel.zoneText
                onSettingsRequested: section => panel.settingsRequested(section)
            }
        }

        Flow {
            id: chips

            readonly property real inOneRow: {
                let width = -chips.spacing;
                for (let i = 0; i < chips.children.length; ++i) {
                    if (chips.children[i] !== chipsOfSeries && !(chips.children[i] as SeriesChip)?.inTable)
                        width += chips.children[i].implicitWidth + chips.spacing;
                }
                return Math.ceil(width);
            }

            objectName: "seriesChips"
            Layout.fillWidth: chartHeading.stacked
            Layout.preferredWidth: chips.inOneRow
            spacing: Tokens.space2

            Repeater {
                id: chipsOfSeries

                model: panel.details.series

                delegate: SeriesChip {
                    id: chip

                    required property int index
                    required property string label
                    required property chartColor seriesColor
                    required property int linePattern
                    required property bool shown

                    // A run's is its row's.
                    inTable: (panel.comparison?.lines ?? []).includes(chip.index)
                    visible: !chip.inTable
                    objectName: `seriesChip${chip.index}`
                    width: Math.min(chip.implicitWidth, chips.width)
                    text: chip.label
                    checkable: true
                    checked: chip.shown
                    leftPadding: Tokens.space3 + swatch.width + Tokens.space1
                    onToggled: panel.showSeries(chip.index, chip.checked)

                    SeriesSwatch {
                        id: swatch

                        x: Tokens.space3
                        anchors.verticalCenter: parent.verticalCenter
                        color: Tokens.seriesColor(chip.seriesColor)
                        linePattern: chip.linePattern
                    }
                }
            }
        }
    }

    Loader {
        id: chartSlot

        objectName: "detailsChartSlot"
        visible: panel.ready
        active: panel.ready
        Layout.fillWidth: true
        sourceComponent: CardChart {
            id: detailsChart

            objectName: "detailsChart"
            chart: panel.details.chart
            surface: panel.details.chart.panel
            paused: panel.chartExpanded
            lag: panel.lag
            firstPlotHeight: own.firstPlotHeight
            onExpandRequested: panel.expandRequested()
            Accessible.name: panel.chartName
        }
    }

    TextLabel {
        objectName: "detailsObservedNote"
        Layout.fillWidth: true
        visible: text !== ""
        transform: LagsBehind {
            lag: panel.lag
        }
        text: panel.details.observedNote
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
        wrapMode: Text.WordWrap
    }

    Rectangle {
        visible: panel.ready
        Layout.fillWidth: true
        implicitHeight: Tokens.outlineWidth
        color: Tokens.divider
        transform: LagsBehind {
            lag: panel.lag
        }
    }

    RowLayout {
        id: footer

        // What was asked for last is what is shown.
        readonly property bool current: !panel.details.refreshing && panel.details.notRefreshed === ""
        // Of the age when it was last shown.
        property real ageHeight: 0

        visible: panel.ready
        Layout.fillWidth: true
        // While newer data are fetched Cancel is in the age's place, which can
        // have had more lines: the card does not move.
        Layout.minimumHeight: panel.details.refreshing ? footer.ageHeight : 0
        spacing: Tokens.space2
        transform: LagsBehind {
            lag: panel.lag
        }

        Icon {
            objectName: "detailsFooterIcon"
            glyph: panel.details.refreshing ? Icons.refresh : footer.current ? Icons.check_circle : Icons.info
            filled: footer.current
            size: Tokens.iconSize - 4
            color: footer.current ? Tokens.positive : Tokens.textSecondary
        }

        NumberLabel {
            objectName: "detailsSummary"
            Layout.fillWidth: true
            // The age beside it wraps before this is cut short.
            Layout.minimumWidth: Math.min(implicitWidth, footer.width / 2)
            text: panel.details.refreshing ? panel.details.refreshingText : panel.details.summary
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
        }

        TextLabel {
            id: fetchAge

            function keepHeight(): void {
                if (fetchAge.visible)
                    footer.ageHeight = fetchAge.height;
            }

            objectName: "detailsFetchAge"
            // In lines where the row has no room, and never wider than its
            // text: in whole pixels, as the row would round a part down and
            // wrap the last word.
            Layout.fillWidth: true
            Layout.preferredWidth: Math.ceil(implicitWidth)
            Layout.maximumWidth: Math.ceil(implicitWidth)
            visible: !panel.details.refreshing
            text: panel.details.fetchAge
            // Its end says how old the data are: none of it is cut off.
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            horizontalAlignment: Text.AlignRight
            color: Tokens.textTertiary
            font.pixelSize: Tokens.captionSize
            onHeightChanged: keepHeight()
            onVisibleChanged: keepHeight()
        }

        Button {
            objectName: "detailsCancelRefreshButton"
            visible: panel.details.refreshing
            // The row stays as high as its text: the card does not move.
            Layout.topMargin: -Tokens.space2
            Layout.bottomMargin: -Tokens.space2
            variant: Button.Quiet
            text: qsTr("Cancel")
            Accessible.name: qsTr("Cancel refresh")
            onClicked: panel.details.cancel()
        }
    }
}
