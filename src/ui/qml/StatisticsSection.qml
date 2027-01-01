// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// Beside the expanded chart: whether the statistics of Details are of the whole
// time or of the window shown, and what they are.
ColumnLayout {
    id: statistics

    required property ComparisonCard card

    // "All measures" is wanted.
    signal measuresRequested

    spacing: Tokens.space2

    SectionHeading {
        Layout.fillWidth: true
        text: qsTr("Statistics for")
    }

    SegmentedControl {
        objectName: "statisticsOf"
        Layout.fillWidth: true
        Accessible.name: qsTr("Statistics for")
        model: [qsTr("Whole range"), qsTr("Window")]
        currentIndex: statistics.card.ofWindow ? 1 : 0
        onActivated: index => statistics.card.ofWindow = index === 1
    }

    component Line: TextLabel {
        Layout.fillWidth: true
        font.pixelSize: Tokens.captionSize
    }

    Line {
        objectName: "statisticsTime"
        visible: text !== ""
        text: statistics.card.timeText
        color: Tokens.textSecondary
        wrapMode: Text.Wrap
    }

    // Many runs scroll.
    FocusScroller {
        id: scroller

        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(implicitHeight, Tokens.statisticsMaxHeight)
        Layout.margins: -scroller.room

        Repeater {
            model: statistics.card.hasRuns ? statistics.card.runs : null

            delegate: ColumnLayout {
                id: run

                required property int index
                required property string name
                required property string summary
                required property string peakSummary
                required property string sentence

                objectName: `statisticsRun${run.index}`
                Layout.fillWidth: true
                Layout.bottomMargin: Tokens.space2
                spacing: 0
                Accessible.role: Accessible.StaticText
                Accessible.name: run.sentence

                Line {
                    text: run.name
                    font.weight: Tokens.weightSemiBold
                    Accessible.ignored: true
                }
                Line {
                    objectName: "statisticsMeasures"
                    text: run.summary
                    color: Tokens.textSecondary
                    wrapMode: Text.Wrap
                    Accessible.ignored: true
                }
                Line {
                    objectName: "statisticsPeak"
                    visible: text !== ""
                    text: run.peakSummary
                    color: Tokens.textSecondary
                    wrapMode: Text.Wrap
                    Accessible.ignored: true
                }
            }
        }

        Repeater {
            model: statistics.card.hasRuns ? null : statistics.card.tiles

            delegate: RowLayout {
                id: tile

                required property int index
                required property string label
                required property string value
                required property string when
                required property string line

                objectName: `statisticsTile${tile.index}`
                Layout.fillWidth: true
                Layout.bottomMargin: Tokens.space1
                spacing: Tokens.space2
                Accessible.role: Accessible.StaticText
                Accessible.name: tile.line

                Line {
                    text: tile.label
                    color: Tokens.textSecondary
                    Accessible.ignored: true
                }
                NumberLabel {
                    text: tile.value
                    font.pixelSize: Tokens.labelSize
                    font.weight: Tokens.weightSemiBold
                    Accessible.ignored: true
                }
                NumberLabel {
                    visible: text !== ""
                    text: tile.when
                    color: Tokens.textTertiary
                    font.pixelSize: Tokens.captionSize
                    Accessible.ignored: true
                }
            }
        }
    }

    LinkButton {
        objectName: "statisticsMeasuresLink"
        Layout.leftMargin: -Tokens.space2
        visible: statistics.card.hasRuns
        enabled: statistics.card.measures.count > 0
        text: qsTr("All measures")
        onClicked: statistics.measuresRequested()
    }
}
