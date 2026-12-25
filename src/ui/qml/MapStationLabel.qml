// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtLocation
import QtPositioning
import MetOceanViewer.Design

// The name of a marked station on the map (docs/gui-design.md §5.5): a
// pill to the right of its ring, the approved mockup's (A2) label. A QML
// item, not a symbol layer, so the station layers never depend on the
// basemap's glyph server. Hidden while the mark is not shown.
MapQuickItem {
    id: label

    required property stationMark mark

    visible: label.mark.shown
    coordinate: QtPositioning.coordinate(label.mark.at.lat, label.mark.at.lon)
    // The pill's left edge clear of the largest ring and of a compared
    // station's letter (test_station_style.cpp), its middle on the station's.
    anchorPoint.x: -Tokens.space6
    anchorPoint.y: pill.height / 2

    sourceItem: Rectangle {
        id: pill

        implicitWidth: name.implicitWidth + 2 * Tokens.space2
        implicitHeight: Tokens.chipHeight - Tokens.space1
        radius: pill.height / 2
        color: Tokens.surfaceSolid
        border.color: Tokens.outline

        TextLabel {
            id: name

            anchors.centerIn: parent
            text: label.mark.name
            color: Tokens.textPrimary
            font.pixelSize: Tokens.labelSize
            font.weight: Tokens.weightSemiBold
        }
    }
}
