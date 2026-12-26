// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQml.Models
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
//   cancel.
// The parts are shown and hidden in one column, not stacked, so the panel
// is as tall as the part it shows.
//
// The chart (ChartView) is made with the data and goes with them, so it
// never shows without a content. The units line under the chart's title
// ("m above MLLW") opens the units quick menu (decision 120): Metric or
// English, and the system's zone, UTC or the named zone set last; each edits
// the one units and zone setting (DisplaySetting), as Settings › Units & time
// does. Its "All time zones…" row asks for that page (settingsRequested).
// Enter on the chart asks for the expanded one (expandRequested).
//
// A part that goes may have the focus: the frame then gives it to `mainItem`,
// so that a fetch takes it from the chart to Cancel, and back when it lands.
ColumnLayout {
    id: panel

    required property Details details
    required property DisplaySetting display

    // The expanded chart is open: this one waits.
    property bool chartExpanded: false

    readonly property bool loading: panel.details.kind === Details.Loading
    readonly property bool ready: panel.details.hasChart
    // The one item to act on in the part that shows; null in a message without
    // Retry.
    readonly property Item mainItem: panel.loading ? cancelButton : panel.ready ? chartSlot.item as Item : panel.details.canRetry ? retryButton : null

    // Settings is wanted at `section`.
    signal settingsRequested(string section)
    // The expanded chart is wanted.
    signal expandRequested

    // Enter on `chart`, which a press may have given the focus without its ring:
    // the keyboard has it now, here and in the expanded chart. With Ctrl, Alt or
    // Meta it is a shortcut's.
    function expandByKey(chart: Item, modifiers: int): bool {
        if ((modifiers & ~Qt.KeypadModifier) !== 0)
            return false;
        QuietFocus.give(chart, Qt.ShortcutFocusReason);
        panel.expandRequested();
        return true;
    }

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

            Icon {
                glyph: panel.details.kind === Details.Failed || panel.details.kind === Details.Stalled ? Icons.warning : Icons.info
                color: panel.details.kind === Details.Failed ? Tokens.danger : Tokens.textSecondary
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
                required property int swatch

                Layout.fillWidth: true
                Layout.preferredWidth: 1
                title: tile.label
                number: tile.value
                time: tile.when
                swatchColor: Tokens.seriesColor(tile.swatch, "")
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

            UnitsButton {
                id: unitsButton

                objectName: "unitsButton"
                Layout.minimumWidth: unitsButton.leastWidth
                Layout.maximumWidth: parent.width
                visible: panel.details.unitLine !== ""
                text: panel.details.unitLine
                zoneName: panel.display.zoneName
                zoneAbbreviation: panel.display.zoneAbbreviation
                onClicked: unitsMenu.open()

                Menu {
                    id: unitsMenu

                    objectName: "unitsMenu"
                    y: unitsButton.height

                    // The units come first, the zones between the
                    // separators: each row is put in its place.
                    function indexOf(row: Item): int {
                        for (let i = 0; i < unitsMenu.count; ++i) {
                            if (unitsMenu.itemAt(i) === row)
                                return i;
                        }
                        return unitsMenu.count;
                    }

                    MenuSeparator {
                        id: beforeZones
                    }
                    MenuSeparator {}
                    MenuRow {
                        objectName: "unitsAllZones"
                        glyph: Icons.settings
                        text: qsTr("All time zones…")
                        onTriggered: panel.settingsRequested("units")
                    }

                    Instantiator {
                        model: panel.display.unitNames

                        delegate: MenuRow {
                            id: unitRow

                            required property int index
                            required property string modelData

                            objectName: `units${unitRow.modelData}`
                            checkable: true
                            checked: panel.display.unitIndex === unitRow.index
                            text: unitRow.modelData
                            // The trigger toggled the check: the setting says.
                            onTriggered: {
                                panel.display.chooseUnits(unitRow.index);
                                unitRow.checked = Qt.binding(() => panel.display.unitIndex === unitRow.index);
                            }
                        }

                        onObjectAdded: (index, row) => unitsMenu.insertItem(index, row as MenuRow)
                        onObjectRemoved: (index, row) => unitsMenu.removeItem(row as MenuRow)
                    }

                    // The zones: the system's, UTC and the one set last.
                    Instantiator {
                        model: panel.display.quickZoneNames

                        delegate: MenuRow {
                            id: zoneRow

                            required property int index
                            required property string modelData

                            checkable: true
                            checked: panel.display.quickZoneIndex === zoneRow.index
                            text: zoneRow.modelData
                            onTriggered: {
                                panel.display.chooseQuickZone(zoneRow.index);
                                zoneRow.checked = Qt.binding(() => panel.display.quickZoneIndex === zoneRow.index);
                            }
                        }

                        onObjectAdded: (index, row) => unitsMenu.insertItem(unitsMenu.indexOf(beforeZones) + 1 + index, row as MenuRow)
                        onObjectRemoved: (index, row) => unitsMenu.removeItem(row as MenuRow)
                    }
                }
            }
        }

        Repeater {
            model: panel.details.series

            delegate: Chip {
                id: chip

                required property int index
                required property string label
                required property int swatch
                required property bool predicted
                required property bool shown

                objectName: `seriesChip${chip.index}`
                text: chip.label
                checkable: true
                checked: chip.shown
                leftPadding: Tokens.space3 + Tokens.space4
                onToggled: panel.details.series.setVisible(chip.index, chip.checked)

                SeriesSwatch {
                    x: Tokens.space3
                    anchors.verticalCenter: parent.verticalCenter
                    color: Tokens.seriesColor(chip.swatch, "")
                    dashed: chip.predicted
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
        sourceComponent: ChartView {
            id: detailsChart

            objectName: "detailsChart"
            chart: panel.details.chart
            surface: panel.details.chart.panel
            paused: panel.chartExpanded
            Keys.onReturnPressed: event => {
                event.accepted = panel.expandByKey(detailsChart, event.modifiers);
            }
            Keys.onEnterPressed: event => {
                event.accepted = panel.expandByKey(detailsChart, event.modifiers);
            }
            Accessible.name: qsTr("%1 chart, %2").arg(panel.details.seriesTitle).arg(panel.details.stationName)
        }
    }

    TextLabel {
        objectName: "detailsObservedNote"
        Layout.fillWidth: true
        visible: text !== ""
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
    }

    RowLayout {
        visible: panel.ready
        Layout.fillWidth: true
        spacing: Tokens.space2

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
            text: panel.details.fetchAge
            color: Tokens.textTertiary
            font.pixelSize: Tokens.captionSize
        }
    }
}
