// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The map's scale bar (docs/gui-design.md §5.6), left of the map controls:
// a round distance (MapScale) and a bar as long as that distance on the
// map, right-aligned in `room` pixels. Main.qml measures the ground
// distance across the room where the bar sits and gives it to MapScale.
// On the attribution's backdrop, so it reads over any basemap. Hidden
// while there is no bar (an end of the room off the map), and where the
// window has no place for it (`hasPlace`).
Rectangle {
    id: scaleBar

    required property MapScale mapScale
    // Whether there is a place for it beside the controls: MapLayout says.
    property bool hasPlace: true
    // Whether it lies over satellite imagery: MapSettings.imagery.
    property bool overImagery: false
    // The longest the bar can be: what Main.qml measures.
    readonly property int room: Tokens.mapScaleWidth - 2 * Tokens.space1
    readonly property int barHeight: 4
    // Where the bar's room starts and its row, in this item's pixels.
    readonly property real roomX: Tokens.space1
    readonly property real barY: barRow.y + barRow.height / 2

    implicitWidth: Tokens.mapScaleWidth
    implicitHeight: distance.implicitHeight + Tokens.space1 + scaleBar.barHeight + 2 * Tokens.space1
    visible: scaleBar.mapScale.shown && scaleBar.hasPlace
    color: Tokens.surfaceSolid
    opacity: scaleBar.overImagery ? Tokens.imageryOverlayOpacity : Tokens.mapOverlayOpacity
    radius: Tokens.radiusSmall

    Accessible.role: Accessible.StaticText
    Accessible.name: qsTr("Map scale: %1").arg(scaleBar.mapScale.label)

    NumberLabel {
        id: distance

        objectName: "scaleLabel"
        anchors.right: parent.right
        anchors.rightMargin: Tokens.space1
        y: Tokens.space1
        text: scaleBar.mapScale.label
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
        Accessible.ignored: true
    }

    // Outlined, its left half filled, as the approved mockup draws it.
    Rectangle {
        id: barRow

        objectName: "scaleBarLine"
        anchors.right: parent.right
        anchors.rightMargin: Tokens.space1
        y: distance.y + distance.implicitHeight + Tokens.space1
        width: scaleBar.mapScale.barWidth
        height: scaleBar.barHeight
        radius: 1
        color: "transparent"
        border.color: Tokens.textSecondary
        border.width: Tokens.outlineWidth

        Rectangle {
            width: parent.width / 2
            height: parent.height
            color: Tokens.textSecondary
        }
    }
}
