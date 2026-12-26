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
// line the chart's place says why.
ColumnLayout {
    id: content

    required property ComparePanel panel
    required property DisplaySetting display

    // The expanded chart is open: this one waits.
    property bool chartExpanded: false

    // The candidate whose refusal was announced last.
    property string refused: ""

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

        // Each station that could not be added is said once.
        function onCandidateChanged() {
            const name = content.panel.candidateNote === "" ? "" : content.panel.candidateName;
            if (name !== "" && name !== content.refused)
                content.Accessible.announce(qsTr("%1. %2").arg(name).arg(content.panel.candidateNote));
            content.refused = name;
        }
    }

    TextLabel {
        objectName: "compareHint"
        Layout.fillWidth: true
        visible: content.panel.count === 0
        text: content.panel.hasCandidate ? qsTr("Add the selected station, or click others on the map with Shift. Up to %1 stations share one chart.").arg(content.panel.capacity) : qsTr("Click stations on the map with Shift to compare them. Up to %1 stations share one chart.").arg(content.panel.capacity)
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
            onSettingsRequested: section => content.settingsRequested(section)
        }
    }

    Loader {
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
            onExpandRequested: content.expandRequested()
            Accessible.name: qsTr("%1 chart, %2").arg(content.panel.chartTitle).arg(content.panel.memberNames)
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
    }

    RowLayout {
        Layout.fillWidth: true
        visible: content.panel.count > 0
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
    }
}
