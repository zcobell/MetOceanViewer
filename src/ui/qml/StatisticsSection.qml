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
    // The tiles of the whole time (Details::stats).
    required property StatListModel tiles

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
        objectName: "statisticsWindow"
        visible: text !== ""
        text: statistics.card.windowText
        color: Tokens.textSecondary
    }

    // Many runs scroll.
    FocusScroller {
        id: scroller

        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(implicitHeight, 240)
        Layout.margins: -scroller.room

        Repeater {
            model: statistics.card.hasTable ? statistics.card.runs : null

            delegate: ColumnLayout {
                id: run

                required property int index
                required property string name
                required property bool waiting
                required property string bias
                required property string rmse
                required property string rSquared
                required property string peak
                required property string peakTiming
                required property string reason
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
                    text: run.waiting ? "…" : run.reason !== "" ? run.reason : qsTr("Bias %1 · RMSE %2 · R² %3").arg(run.bias).arg(run.rmse).arg(run.rSquared)
                    color: Tokens.textSecondary
                    wrapMode: Text.Wrap
                    Accessible.ignored: true
                }
                Line {
                    visible: !run.waiting && run.reason === ""
                    text: qsTr("Peak %1").arg([run.peak, run.peakTiming].filter(part => part !== "").join(", "))
                    color: Tokens.textSecondary
                    wrapMode: Text.Wrap
                    Accessible.ignored: true
                }
            }
        }

        Repeater {
            model: statistics.card.hasTable ? null : statistics.card.windowText !== "" ? statistics.card.windowTiles : statistics.tiles

            delegate: RowLayout {
                id: tile

                required property string label
                required property string value
                required property string when

                Layout.fillWidth: true
                Layout.bottomMargin: Tokens.space1
                spacing: Tokens.space2

                Line {
                    text: tile.label
                    color: Tokens.textSecondary
                }
                NumberLabel {
                    text: tile.value
                    font.pixelSize: Tokens.labelSize
                    font.weight: Tokens.weightSemiBold
                }
                NumberLabel {
                    visible: text !== ""
                    text: tile.when
                    color: Tokens.textTertiary
                    font.pixelSize: Tokens.captionSize
                }
            }
        }
    }

    LinkButton {
        objectName: "statisticsMeasuresLink"
        Layout.leftMargin: -Tokens.space2
        visible: statistics.card.hasTable
        enabled: statistics.card.measures.count > 0
        text: qsTr("All measures")
        onClicked: statistics.measuresRequested()
    }
}
