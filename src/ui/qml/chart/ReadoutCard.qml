// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer
import MetOceanViewer.Design

// The values at the crosshair, beside it (docs/chart-design.md §7.1): the time,
// then each series the panes show. With more than three of them only their marks
// and values, in two columns. It stands right of the crosshair, or left of it
// where the plot ends. Its user gives it a y; its parent begins where the plots
// do.
//
// Only to look at: the pointer goes through it to the plots, and a screen
// reader has the crosshair's description.
Item {
    id: card

    required property ChartSurface surface
    required property real plotWidth

    readonly property chartCursor cursor: card.surface.cursor
    readonly property bool compact: card.surface.drawnSeriesCount > 3
    readonly property real roomAfter: card.plotWidth - card.cursor.x - Tokens.space3
    readonly property real roomBefore: card.cursor.x - Tokens.space3
    // Where neither side has the room, the wider one.
    readonly property bool after: card.roomAfter >= card.width || card.roomAfter >= card.roomBefore

    visible: card.cursor.shown
    enabled: false
    x: Math.round(card.after ? card.cursor.x + Tokens.space3 : card.cursor.x - Tokens.space3 - card.width)
    width: Math.ceil(content.implicitWidth) + 2 * Tokens.space3
    height: Math.ceil(content.implicitHeight) + 2 * Tokens.space2
    Accessible.ignored: true

    component SeriesRow: RowLayout {
        id: row

        required property int swatch
        required property string letter
        required property bool predicted
        required property string label
        required property bool drawn
        required property int valueState
        required property string valueText

        readonly property bool hasValue: row.valueState === ReadoutListModel.Value

        objectName: "readoutRow"
        visible: row.drawn
        spacing: Tokens.space2

        SeriesMark {
            swatch: row.swatch
            letter: row.letter
            predicted: row.predicted
        }

        TextLabel {
            objectName: "readoutLabel"
            visible: !card.compact
            Layout.maximumWidth: Tokens.readoutLabelMaxWidth
            text: row.label
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            Accessible.ignored: true
        }

        NumberLabel {
            objectName: "readoutValue"
            Layout.fillWidth: true
            Layout.leftMargin: card.compact ? 0 : Tokens.space2
            horizontalAlignment: Text.AlignRight
            text: row.valueText
            // "Missing", "Dry" and the dash are no values.
            color: row.hasValue ? Tokens.textPrimary : Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            font.weight: row.hasValue ? Tokens.weightSemiBold : Tokens.weightMedium
            Accessible.ignored: true
        }
    }

    RaisedSurface {
        anchors.fill: parent
        elevation: Tokens.elevationCard
        color: Tokens.surfaceSolid
        radius: Tokens.radiusMedium
    }

    ColumnLayout {
        id: content

        x: Tokens.space3
        y: Tokens.space2
        width: card.width - 2 * Tokens.space3
        spacing: Tokens.space1

        NumberLabel {
            objectName: "readoutTime"
            text: card.cursor.timeText
            font.pixelSize: Tokens.captionSize
            font.weight: Tokens.weightSemiBold
            Accessible.ignored: true
        }

        GridLayout {
            columns: card.compact ? 2 : 1
            columnSpacing: Tokens.space4
            rowSpacing: Tokens.space1

            Repeater {
                model: card.surface.readout

                delegate: SeriesRow {
                    Layout.fillWidth: true
                }
            }
        }
    }
}
