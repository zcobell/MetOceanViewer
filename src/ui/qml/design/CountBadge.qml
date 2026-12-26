// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// A count at the top right corner of the item it is declared in, an icon as a
// rule (docs/gui-design.md §6.4); none when 0. Screen readers do not see it:
// say what it counts in the control's Accessible.description.
Rectangle {
    id: badge

    property int count: 0

    objectName: "badge"
    x: parent ? parent.width - width / 2 : 0
    y: -height / 2
    visible: badge.count > 0
    implicitWidth: Math.max(Tokens.badgeSize, label.implicitWidth + 2 * Tokens.space1)
    implicitHeight: Tokens.badgeSize
    radius: height / 2
    color: Tokens.accent
    // Cuts the badge out of the icon under it.
    border.color: Tokens.surfaceSolid
    border.width: Tokens.badgeRing

    NumberLabel {
        id: label

        anchors.centerIn: parent
        text: badge.count
        color: Tokens.textOnAccent
        font.pixelSize: Tokens.captionSize
        font.weight: Tokens.weightSemiBold
        Accessible.ignored: true
    }
}
