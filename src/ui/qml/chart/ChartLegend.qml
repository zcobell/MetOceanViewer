// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer
import MetOceanViewer.Design

// The series of the expanded chart in a column beside it (docs/chart-design.md
// §7.2): each with a check box that shows or hides it, its mark and its value at
// the crosshair, under the crosshair's time. All of `surface`'s are here, the
// hidden ones too. A list that is too long scrolls, and follows the focus.
//
// It shows what the last frame of `surface` has: a ChartView shows that surface,
// which makes the frames.
ColumnLayout {
    id: legend

    required property Chart chart
    required property ChartSurface surface
    // What it lists.
    required property string heading
    // Whether the panes beside it scroll, and the hint says how.
    required property bool panesScroll

    spacing: Tokens.space3

    // The box, then the mark, the name and the value, all of it to press.
    component SeriesBox: CheckBox {
        id: box

        required property int index
        required property string label
        required property int swatch
        required property string letter
        required property bool predicted
        required property bool seriesVisible
        required property int valueState
        required property string valueText

        objectName: `legendSeries${box.index}`
        horizontalPadding: 0
        verticalPadding: Tokens.space2
        text: box.label
        checked: box.seriesVisible
        Accessible.description: box.valueText
        onToggled: legend.chart.setVisible(box.index, box.checked)

        contentItem: RowLayout {
            spacing: Tokens.space2

            SeriesMark {
                Layout.leftMargin: box.indicator.width + box.spacing
                swatch: box.swatch
                letter: box.letter
                predicted: box.predicted
            }

            TextLabel {
                Layout.fillWidth: true
                text: box.label
                Accessible.ignored: true
            }

            ReadoutValue {
                objectName: "legendValue"
                valueState: box.valueState
                text: box.valueText
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Tokens.space2

        SectionHeading {
            Layout.fillWidth: true
            text: legend.heading
        }

        NumberLabel {
            objectName: "legendTime"
            // Empty it keeps its height, and the boxes their places.
            text: legend.surface.cursor.shown ? qsTr("at %1").arg(legend.surface.cursor.timeText) : ""
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            // The chart announces it.
            Accessible.ignored: true
        }
    }

    Flickable {
        id: scroller

        // Room for the boxes' focus rings.
        readonly property int ringRoom: Tokens.focusRingWidth + 2

        function reveal(item: Item) {
            const top = item.mapToItem(scroller.contentItem, 0, 0).y;
            scroller.contentY = Math.max(top + item.height - scroller.height, Math.min(top, scroller.contentY));
        }

        objectName: "legendScroller"
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.leftMargin: -scroller.ringRoom
        Layout.rightMargin: -scroller.ringRoom
        contentWidth: width
        contentHeight: rows.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        interactive: scroller.contentHeight > scroller.height

        Column {
            id: rows

            x: scroller.ringRoom
            width: scroller.width - 2 * scroller.ringRoom

            Repeater {
                model: legend.surface.readout

                delegate: SeriesBox {
                    id: row

                    width: rows.width
                    onActiveFocusChanged: {
                        if (row.activeFocus)
                            scroller.reveal(row);
                    }
                }
            }
        }
    }

    TextLabel {
        objectName: "legendHint"
        Layout.fillWidth: true
        text: legend.panesScroll ? qsTr("Drag to pan, wheel to zoom. ← → step the crosshair, ↑ ↓ scroll, 0 resets.") : qsTr("Drag to pan, wheel to zoom. ← → step the crosshair, 0 resets.")
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
        wrapMode: Text.Wrap
    }
}
