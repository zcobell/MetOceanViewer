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
// - Ready: the stat tiles, the chart's title and the series (each a chip
//   that shows or hides it), the chart and the footer (count,
//   interval, fetch age);
// - any other kind: its message, with Retry after a failure, a stall or a
//   cancel, and the way back to the data of an open session, when newer ones
//   were asked for in their place.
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

    spacing: Tokens.space4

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
            glyph: Icons.refresh
            text: qsTr("Retry")
            onClicked: panel.details.retry()
        }

        Button {
            objectName: "detailsShowSavedButton"
            visible: panel.details.canShowSaved
            variant: Button.Quiet
            text: qsTr("Show the saved data")
            onClicked: panel.details.showSaved()
        }
    }

    // ---- Ready -------------------------------------------------------------

    RowLayout {
        objectName: "detailsStats"
        // A row that empties keeps its height.
        visible: panel.ready && tiles.count > 0
        Layout.fillWidth: true
        spacing: Tokens.space2

        Repeater {
            id: tiles

            model: panel.details.stats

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
                time: tile.when
                swatchColor: Tokens.seriesColor(tile.seriesColor)
            }
        }
    }

    RowLayout {
        visible: panel.ready
        Layout.fillWidth: true
        spacing: Tokens.space2

        ColumnLayout {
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
                onSettingsRequested: section => panel.settingsRequested(section)
            }
        }

        Repeater {
            model: panel.details.series

            delegate: Chip {
                id: chip

                required property int index
                required property string label
                required property chartColor seriesColor
                required property int linePattern
                required property bool shown

                objectName: `seriesChip${chip.index}`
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
        visible: panel.ready
        Layout.fillWidth: true
        spacing: Tokens.space2
        transform: LagsBehind {
            lag: panel.lag
        }

        Icon {
            glyph: Icons.check_circle
            filled: true
            size: Tokens.iconSize - 4
            color: Tokens.positive
        }

        NumberLabel {
            objectName: "detailsSummary"
            Layout.fillWidth: true
            text: panel.details.summary
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
        }

        TextLabel {
            objectName: "detailsFetchAge"
            text: panel.details.fetchAge
            color: Tokens.textTertiary
            font.pixelSize: Tokens.captionSize
        }

        // Of saved data that newer ones were to replace, and did not.
        Button {
            objectName: "detailsAskAgainButton"
            visible: panel.details.canRetry
            variant: Button.Quiet
            glyph: Icons.refresh
            text: qsTr("Retry")
            onClicked: panel.details.retry()
        }
    }
}
