// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The card's content in Compare mode (docs/chart-design.md §7.3), in the
// DetailsFrame where Station mode has the DetailsPanel: the compared stations,
// the selected one while it is not among them, their chart, with each one's
// letter at its line's end, and how many of them have loaded. While none has a
// line the chart's place says why. After "Remove all" it says so in the list's
// place, with Undo, until a station is added.
ColumnLayout {
    id: content

    required property ComparePanel panel
    required property DisplaySetting display
    // The chart's name for screen readers.
    required property string chartName

    // The expanded chart is open: this one waits.
    property bool chartExpanded: false
    // What stands under the plots is this far above its place (CardGrowth).
    property int lag: 0
    // The height of the plots; 0 without a chart.
    readonly property real plotsHeight: own.chart?.plotsHeight ?? 0

    // The chart fades from the measure before.
    function showMeasure(index: int) {
        const change = () => content.panel.measureIndex = index;
        if (own.chart)
            own.chart.changeView(change);
        else
            change();
    }

    // Takes all stations out, and gives the focus to Undo.
    function clear(byKeyboard: bool) {
        content.panel.clear();
        QuietFocus.give(undo, byKeyboard ? Qt.TabFocusReason : Qt.OtherFocusReason);
    }

    QtObject {
        id: own

        readonly property ChartView chart: chartSlot.visible ? chartSlot.item as ChartView : null
    }

    // Settings is wanted at `section`.
    signal settingsRequested(string section)
    // The expanded chart is wanted.
    signal expandRequested

    spacing: Tokens.space3
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Compare")

    Connections {
        target: content.panel

        function onAnnounced(text: string) {
            content.Accessible.announce(text);
        }
    }

    RowLayout {
        objectName: "compareCleared"
        Layout.fillWidth: true
        visible: content.panel.canUndoClear
        spacing: Tokens.space3

        TextLabel {
            objectName: "compareClearedText"
            Layout.fillWidth: true
            text: content.panel.clearedText
            font.weight: Tokens.weightMedium
        }

        Button {
            id: undo

            objectName: "compareUndoClear"
            variant: Button.Quiet
            text: qsTr("Undo")
            Accessible.name: content.panel.undoName
            // It goes with its row: the focus goes to the list that is back.
            onClicked: {
                const byKeyboard = undo.visualFocus;
                content.panel.undoClear();
                members.take(byKeyboard);
            }
        }
    }

    TextLabel {
        objectName: "compareHint"
        Layout.fillWidth: true
        visible: content.panel.count === 0
        text: (content.panel.hasCandidate ? qsTr("Add the selected station, or others: click them on the map with Shift, or press Shift+Enter on them in the search. Up to %1 stations share one chart.") : qsTr("To compare stations, click them on the map with Shift, or press Shift+Enter on them in the search. Up to %1 stations share one chart.")).arg(content.panel.capacity)
        color: Tokens.textSecondary
        wrapMode: Text.WordWrap
    }

    CompareMembers {
        id: members

        objectName: "compareMembers"
        Layout.fillWidth: true
        visible: content.panel.count > 0
        panel: content.panel
    }

    CompareCandidate {
        objectName: "compareCandidate"
        Layout.fillWidth: true
        visible: content.panel.hasCandidate
        panel: content.panel
        // Add goes with its row: the focus goes to the station's new one.
        onAddRequested: byKeyboard => {
            content.panel.addCandidate();
            members.take(byKeyboard);
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: content.panel.hasChart
        spacing: 0

        TextLabel {
            objectName: "compareChartTitle"
            Layout.fillWidth: true
            text: content.panel.chartTitle
            font.weight: Tokens.weightSemiBold
        }

        UnitsField {
            objectName: "compareUnits"
            displaySetting: content.display
            text: content.panel.unitLine
            chartZone: content.panel.chart.panel.zoneText
            onSettingsRequested: section => content.settingsRequested(section)
        }
    }

    Loader {
        id: chartSlot

        objectName: "compareChartSlot"
        Layout.fillWidth: true
        visible: content.panel.hasChart
        // Stations are added in Station mode too: no chart is made behind it.
        active: content.panel.hasChart && content.panel.comparing
        sourceComponent: CardChart {
            objectName: "compareChart"
            chart: content.panel.chart
            surface: content.panel.chart.panel
            lettersAtEnds: true
            paused: content.chartExpanded
            lag: content.lag
            onExpandRequested: content.expandRequested()
            Accessible.name: content.chartName
        }
    }

    // The chart's place while there is no line.
    Rectangle {
        objectName: "compareNoChart"
        Layout.fillWidth: true
        visible: content.panel.noChartText !== ""
        implicitHeight: Tokens.chartHeight
        radius: Tokens.radiusMedium
        color: Tokens.surfaceSunken

        TextLabel {
            anchors.centerIn: parent
            width: Math.min(implicitWidth, parent.width - 2 * Tokens.space4)
            text: content.panel.noChartText
            color: Tokens.textSecondary
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }
    }

    Rectangle {
        Layout.fillWidth: true
        visible: content.panel.count > 0
        implicitHeight: Tokens.outlineWidth
        color: Tokens.divider
        transform: LagsBehind {
            lag: content.lag
        }
    }

    RowLayout {
        Layout.fillWidth: true
        visible: content.panel.count > 0
        transform: LagsBehind {
            lag: content.lag
        }
        spacing: Tokens.space2

        Icon {
            glyph: content.panel.allLoaded ? Icons.check_circle : Icons.info
            filled: content.panel.allLoaded
            size: Tokens.iconSize - 4
            color: content.panel.allLoaded ? Tokens.positive : Tokens.textSecondary
        }

        NumberLabel {
            objectName: "compareLoaded"
            Layout.fillWidth: true
            text: content.panel.loadedText
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
        }

        NumberLabel {
            objectName: "compareSaved"
            visible: text !== ""
            text: content.panel.savedText
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
        }
    }
}
