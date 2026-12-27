// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer.Design

// What lies under the drawer's rail while its panel is open (docs/gui-design.md
// §6.6, decision 146): the rail's column a step darker than the panel, and in it
// the open tab, cut from the panel's own surface, which runs into the panel with
// concave corners where the two meet. The drawer's card is round at the strip's
// left; the panel is at its right.
Item {
    id: strip

    // The open tab: its left edge, its top and its height in the strip.
    required property real tabLeft
    required property real tabTop
    required property real tabHeight

    // The curve of the corners the tab and the panel make.
    readonly property int cornerRadius: Tokens.radiusSmall

    implicitWidth: Tokens.railWidth

    Rectangle {
        objectName: "railStrip"
        // Inside the card's outline, up to the panel.
        anchors.fill: parent
        anchors.margins: Tokens.outlineWidth
        anchors.rightMargin: 0
        topLeftRadius: Tokens.radiusLarge - Tokens.outlineWidth
        bottomLeftRadius: topLeftRadius
        color: Tokens.railStrip
    }

    Rectangle {
        objectName: "openTab"
        x: strip.tabLeft
        y: strip.tabTop
        width: strip.width - x
        height: strip.tabHeight
        topLeftRadius: Tokens.radiusMedium
        bottomLeftRadius: Tokens.radiusMedium
        color: Tokens.surfaceSolid
    }

    // A concave corner: a square of the panel, the strip's round corner on it.
    component Corner: Rectangle {
        property alias stripTopRight: over.topRightRadius
        property alias stripBottomRight: over.bottomRightRadius

        x: strip.width - width
        width: strip.cornerRadius
        height: strip.cornerRadius
        color: Tokens.surfaceSolid

        Rectangle {
            id: over

            anchors.fill: parent
            color: Tokens.railStrip
        }
    }

    Corner {
        y: strip.tabTop - height
        stripBottomRight: strip.cornerRadius
    }
    Corner {
        y: strip.tabTop + strip.tabHeight
        stripTopRight: strip.cornerRadius
    }
}
