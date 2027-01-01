// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// "All measures" of the runs beside a gauge (ComparisonCard::measures): a row a
// measure with what it says, a column a run.
DialogFrame {
    id: dialog

    required property ComparisonCard card

    objectName: "measuresDialog"
    title: qsTr("Model comparison")
    subtitle: dialog.card.subtitle
    glyph: Icons.compare_arrows
    bodyPadding: 0

    // Save the numbers as a file.
    signal exportRequested

    leadingButtons: Button {
        objectName: "exportStatisticsButton"
        glyph: Icons.download
        text: qsTr("Export CSV…")
        // None while the first numbers are on their way.
        enabled: dialog.card.measures.count > 0
        onClicked: dialog.exportRequested()
    }
    buttons: Button {
        objectName: "doneButton"
        variant: Button.Primary
        text: qsTr("Done")
        onClicked: dialog.close()
    }

    // The gauge is another one, or nothing is compared any more.
    readonly property Connections followed: Connections {
        target: dialog.card

        function onChanged() {
            if (!dialog.card.hasRuns)
                dialog.close();
        }
    }

    // It scrolls where the window is too low for it.
    FocusScroller {
        objectName: "measuresBody"
        width: parent ? parent.width : implicitWidth
        height: parent ? parent.height : implicitHeight
        room: Tokens.space6

        ColumnLayout {
            id: table

            // Narrower where many runs share the room.
            readonly property int columnWidth: Math.max(Tokens.measuresRunMinWidth, Math.min(Tokens.measuresRunMaxWidth, Tokens.measuresRunsWidth / Math.max(1, dialog.card.runs.count)))

            Layout.fillWidth: true
            Layout.preferredWidth: Math.max(Tokens.measuresMinWidth, Tokens.measuresNameWidth + dialog.card.runs.count * table.columnWidth)
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.bottomMargin: Tokens.space2
                spacing: 0

                TextLabel {
                    objectName: "measuresGauge"
                    Layout.fillWidth: true
                    text: qsTr("Observed: %1").arg(dialog.card.gaugeName)
                    color: Tokens.textSecondary
                }

                Repeater {
                    model: dialog.card.runs

                    delegate: Item {
                        id: head

                        required property string name
                        required property chartColor seriesColor
                        required property int linePattern

                        implicitWidth: table.columnWidth
                        implicitHeight: runName.implicitHeight

                        Row {
                            anchors.right: parent.right
                            spacing: Tokens.space1

                            SeriesSwatch {
                                id: swatch

                                anchors.verticalCenter: parent.verticalCenter
                                color: Tokens.seriesColor(head.seriesColor)
                                linePattern: head.linePattern
                            }
                            TextLabel {
                                id: runName

                                width: Math.min(Math.ceil(implicitWidth), table.columnWidth - swatch.width - Tokens.space3)
                                text: head.name
                                font.weight: Tokens.weightSemiBold
                            }
                        }
                    }
                }
            }

            Repeater {
                model: dialog.card.measures

                delegate: ColumnLayout {
                    id: measure

                    required property int index
                    required property string name
                    required property string meaning
                    required property list<string> values
                    required property list<bool> known

                    objectName: `measure${measure.index}`
                    Layout.fillWidth: true
                    spacing: 0
                    Accessible.role: Accessible.StaticText
                    Accessible.name: `${measure.name}: ${measure.values.join(", ")}`
                    Accessible.description: measure.meaning

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: Tokens.outlineWidth
                        color: Tokens.divider
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: Tokens.space1
                        Layout.bottomMargin: Tokens.space1
                        spacing: 0

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0

                            TextLabel {
                                text: measure.name
                                font.weight: Tokens.weightMedium
                                Accessible.ignored: true
                            }
                            TextLabel {
                                Layout.fillWidth: true
                                text: measure.meaning
                                color: Tokens.textSecondary
                                font.pixelSize: Tokens.captionSize
                                Accessible.ignored: true
                            }
                        }
                        Repeater {
                            model: measure.values

                            delegate: NumberLabel {
                                required property int index
                                required property string modelData

                                Layout.preferredWidth: table.columnWidth
                                leftPadding: Tokens.space2
                                text: modelData
                                color: measure.known[index] ? Tokens.textPrimary : Tokens.textSecondary
                                horizontalAlignment: Text.AlignRight
                                wrapMode: Text.Wrap
                                Accessible.ignored: true
                            }
                        }
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                implicitHeight: Tokens.outlineWidth
                color: Tokens.divider
            }

            Toggle {
                id: same

                objectName: "sameTimes"
                Layout.topMargin: Tokens.space3
                visible: text !== ""
                text: dialog.card.sameTimesText
                onToggled: dialog.card.sameTimes = same.checked

                // Not a plain binding, which a click would break.
                Binding {
                    same.checked: dialog.card.sameTimes
                }
            }

            TextLabel {
                objectName: "measuresNote"
                Layout.fillWidth: true
                Layout.topMargin: Tokens.space2
                visible: text !== ""
                text: dialog.card.details
                color: Tokens.textSecondary
                font.pixelSize: Tokens.labelSize
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
            TextLabel {
                Layout.fillWidth: true
                Layout.topMargin: Tokens.space2
                text: qsTr("A run with a value every hour can miss up to 3 % of a tide's height.")
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                wrapMode: Text.Wrap
            }
        }
    }
}
