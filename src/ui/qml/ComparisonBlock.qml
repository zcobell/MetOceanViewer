// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// "Model comparison" in Details (ComparisonCard): over the chart, in place of
// the stat tiles, a row for each run with its measures and its peak; under them
// the gauge's highest values, and what a peak that was not observed leaves open.
// Without a table it says why, and has the button that helps.
//
// Where the card is low (`low`) those two lines are behind an info button, so
// that the chart stands whole under the table.
Rectangle {
    id: block

    required property ComparisonCard card
    property bool low: false

    // The heights of the block that is `low` and of the one that is not,
    // whichever it is now.
    readonly property real lowHeight: rows.implicitHeight + 2 * Tokens.space2
    readonly property real wholeHeight: block.lowHeight + (highest.wanted ? highest.implicitHeight + rows.spacing : 0) + (note.wanted ? note.implicitHeight + rows.spacing : 0)

    // "All measures" is wanted.
    signal measuresRequested
    // The line `index` of the chart is to be shown or hidden.
    signal lineToggled(int index, bool shown)

    // Opens the list of gauges, as its button does.
    function openPairs() {
        if (pairButton.visible)
            pairs.open();
    }

    implicitHeight: block.low ? block.lowHeight : block.wholeHeight
    radius: Tokens.radiusMedium
    color: Tokens.surfaceSunken
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Model comparison")

    // The columns of the table after the runs' names.
    readonly property list<int> widths: [44, 66, 62, 42, 112]

    component Head: TextLabel {
        required property int column

        Layout.preferredWidth: block.widths[column]
        horizontalAlignment: Text.AlignRight
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
    }
    component Value: NumberLabel {
        required property int column

        Layout.preferredWidth: block.widths[column]
        horizontalAlignment: Text.AlignRight
        font.pixelSize: Tokens.labelSize
        // The row says them all.
        Accessible.ignored: true
    }

    component RunLine: ColumnLayout {
        id: run

        required property int index
        required property string name
        required property chartColor seriesColor
        required property int linePattern
        required property int line
        required property bool lineShown
        required property string against
        required property bool waiting
        required property string matched
        required property string bias
        required property string rmse
        required property string rSquared
        required property string peak
        required property string peakTiming
        required property bool peakKnown
        required property string reason
        required property string wayOut
        required property string sentence

        objectName: `comparedRun${run.index}`
        spacing: 0
        Accessible.role: Accessible.StaticText
        Accessible.name: run.sentence

        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: Tokens.chipHeight + Tokens.space1
            spacing: 0

            Item {
                Layout.fillWidth: true
                implicitHeight: chip.implicitHeight

                Chip {
                    id: chip

                    objectName: `runChip${run.index}`
                    width: Math.min(Math.ceil(chip.implicitWidth), parent.width - Tokens.space1)
                    text: run.name
                    onSunken: true
                    // One past the most lines of a chart has none to hide.
                    checkable: run.line >= 0
                    leftPadding: Tokens.space3 + swatch.width + Tokens.space1
                    onToggled: block.lineToggled(run.line, chip.checked)

                    // Not a plain binding, which a click would break.
                    Binding {
                        chip.checked: run.lineShown
                    }

                    SeriesSwatch {
                        id: swatch

                        x: Tokens.space3
                        anchors.verticalCenter: parent.verticalCenter
                        color: Tokens.seriesColor(run.seriesColor)
                        linePattern: run.linePattern
                    }
                }
            }

            Value {
                column: 0
                visible: run.reason === ""
                text: run.waiting ? "…" : run.matched
            }
            Value {
                column: 1
                visible: run.reason === ""
                text: run.bias
            }
            Value {
                column: 2
                visible: run.reason === ""
                text: run.rmse
            }
            Value {
                column: 3
                visible: run.reason === ""
                text: run.rSquared
            }
            ColumnLayout {
                Layout.preferredWidth: block.widths[4]
                visible: run.reason === ""
                spacing: 0

                Value {
                    objectName: "runPeak"
                    column: 4
                    text: run.peak
                    color: run.peakKnown ? Tokens.textPrimary : Tokens.textSecondary
                }
                Value {
                    column: 4
                    visible: text !== ""
                    text: run.peakTiming
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.captionSize
                }
            }

            TextLabel {
                objectName: "runReason"
                Layout.preferredWidth: block.widths.reduce((sum, width) => sum + width, 0)
                visible: run.reason !== ""
                text: run.reason
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                Accessible.ignored: true
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: run.against !== "" || run.wayOut !== ""
            spacing: Tokens.space2

            TextLabel {
                Layout.fillWidth: true
                Layout.leftMargin: Tokens.space3
                text: run.against
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                Accessible.ignored: true
            }
            LinkButton {
                objectName: `runWayOut${run.index}`
                visible: run.wayOut !== ""
                text: run.wayOut
                onClicked: block.card.takeWayOut(run.index)
            }
        }
    }

    ColumnLayout {
        id: rows

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: Tokens.space3
        anchors.rightMargin: Tokens.space3
        anchors.topMargin: Tokens.space2
        spacing: Tokens.space1

        RowLayout {
            Layout.fillWidth: true
            spacing: Tokens.space1

            TextLabel {
                Layout.minimumWidth: Math.ceil(implicitWidth)
                text: qsTr("Model comparison")
                font.weight: Tokens.weightSemiBold
                Accessible.role: Accessible.Heading
            }
            PairButton {
                id: pairButton

                objectName: "pairButton"
                Layout.fillWidth: true
                Layout.maximumWidth: Math.ceil(implicitWidth)
                visible: text !== ""
                text: block.card.pairText
                onClicked: pairs.toggle()

                PairPopover {
                    id: pairs

                    objectName: "pairPopover"
                    y: pairButton.height + Tokens.space1
                    picker: block.card.pairs
                }
            }
            Item {
                Layout.fillWidth: true
            }
            IconButton {
                objectName: "comparisonInfo"
                Layout.preferredHeight: Tokens.chipHeight
                visible: block.low && block.card.details !== ""
                glyph: Icons.info
                text: block.card.details
            }
            LinkButton {
                objectName: "allMeasures"
                visible: block.card.hasTable
                enabled: block.card.measures.count > 0
                text: qsTr("All measures")
                onClicked: block.measuresRequested()
            }
        }

        TextLabel {
            objectName: "comparisonWindow"
            Layout.fillWidth: true
            visible: text !== "" && block.card.hasTable
            text: block.card.windowText === "" ? "" : qsTr("In the window: %1").arg(block.card.windowText)
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
        }

        RowLayout {
            Layout.fillWidth: true
            visible: block.card.hasTable
            spacing: 0
            // Each row names its numbers.
            Accessible.ignored: true

            Item {
                Layout.fillWidth: true
            }
            Head {
                column: 0
                text: qsTr("n")
            }
            Head {
                column: 1
                text: qsTr("Bias")
            }
            Head {
                column: 2
                text: qsTr("RMSE")
            }
            Head {
                column: 3
                text: qsTr("R²")
            }
            Head {
                column: 4
                text: qsTr("Peak")
            }
        }

        Repeater {
            model: block.card.runs

            delegate: RunLine {
                Layout.fillWidth: true
            }
        }

        TextLabel {
            objectName: "comparisonReason"
            Layout.fillWidth: true
            visible: text !== ""
            text: block.card.reason
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }
        LinkButton {
            objectName: "comparisonWayOut"
            Layout.leftMargin: -Tokens.space2
            visible: text !== ""
            text: block.card.wayOut
            onClicked: block.card.takeWayOut(-1)
        }
    }

    Flow {
        id: highest

        readonly property bool wanted: values.count > 0

        objectName: "highestValues"
        anchors.left: rows.left
        anchors.right: rows.right
        anchors.top: rows.bottom
        anchors.topMargin: rows.spacing
        visible: highest.wanted && !block.low
        spacing: Tokens.space1

        Repeater {
            id: values

            model: block.card.highest

            delegate: Row {
                id: value

                required property string label
                required property string value
                required property string when
                required property chartColor seriesColor

                spacing: Tokens.space1
                rightPadding: Tokens.space2

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: Tokens.space2
                    height: Tokens.space2
                    radius: width / 2
                    color: Tokens.seriesColor(value.seriesColor)
                }
                NumberLabel {
                    text: qsTr("%1 %2 %3").arg(value.label).arg(value.value).arg(value.when)
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.captionSize
                }
            }
        }
    }

    RowLayout {
        id: note

        readonly property bool wanted: block.card.note !== ""

        anchors.left: rows.left
        anchors.right: rows.right
        anchors.top: highest.wanted ? highest.bottom : rows.bottom
        anchors.topMargin: rows.spacing
        visible: note.wanted && !block.low
        spacing: Tokens.space1

        Icon {
            Layout.alignment: Qt.AlignTop
            glyph: Icons.info
            size: Tokens.iconSize - 4
            color: Tokens.textSecondary
        }
        TextLabel {
            objectName: "comparisonNote"
            Layout.fillWidth: true
            text: block.card.note
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }
    }
}
