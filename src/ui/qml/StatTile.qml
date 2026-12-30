// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// A headline statistic of the Details panel (docs/gui-design.md §4.7): its
// label after the swatch of the series it is of (none if transparent), the value large with
// tabular digits, and a note on it, such as when it was measured. One name to
// screen readers:
// "Peak observed, 0.30 m, Oct 1, 03:06".
Rectangle {
    id: tile

    property string title
    property string number
    property string note
    property color swatchColor: "transparent"

    implicitHeight: Math.max(Tokens.statTileHeight, column.implicitHeight + 2 * Tokens.space3)
    radius: Tokens.radiusMedium
    color: Tokens.surfaceSunken
    Accessible.role: Accessible.StaticText
    Accessible.name: [tile.title, tile.number, tile.note].filter(part => part !== "").join(", ")

    ColumnLayout {
        id: column

        anchors.fill: parent
        anchors.margins: Tokens.space3
        spacing: 2

        RowLayout {
            Layout.fillWidth: true
            spacing: Tokens.space1 + 2

            Rectangle {
                visible: tile.swatchColor.a > 0
                implicitWidth: Tokens.space2
                implicitHeight: Tokens.space2
                radius: width / 2
                color: tile.swatchColor
            }

            TextLabel {
                Layout.fillWidth: true
                text: tile.title
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                font.weight: Tokens.weightMedium
                Accessible.ignored: true
            }
        }

        NumberLabel {
            Layout.fillWidth: true
            text: tile.number
            font.pixelSize: Tokens.headlineSize
            font.weight: Tokens.weightSemiBold
            Accessible.ignored: true
        }

        // With its year, or the zone of an hour that comes twice, a time can
        // be wider than the tile: on two lines then, never cut.
        NumberLabel {
            objectName: "statTime"
            Layout.fillWidth: true
            text: tile.note
            color: Tokens.textTertiary
            font.pixelSize: Tokens.captionSize
            wrapMode: Text.WordWrap
            Accessible.ignored: true
        }
    }
}
