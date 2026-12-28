// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// A station's name and its network on a pill over the map, at most `roomWidth`
// wide: the name gives way first.
Rectangle {
    id: tag

    required property string name
    required property string network
    required property real roomWidth
    readonly property bool isCut: nameText.truncated
    readonly property real networkSpan: networkText.visible ? networkText.implicitWidth + Tokens.space2 : 0

    implicitWidth: Math.min(tag.roomWidth, Math.ceil(nameText.implicitWidth) + tag.networkSpan + 2 * Tokens.space2)
    implicitHeight: Tokens.stationDiscSize
    radius: height / 2
    color: Tokens.surfaceSolid
    border.color: Tokens.outline

    TextLabel {
        id: nameText

        anchors.left: parent.left
        anchors.leftMargin: Tokens.space2
        anchors.verticalCenter: parent.verticalCenter
        width: tag.width - tag.networkSpan - 2 * Tokens.space2
        text: tag.name
        font.pixelSize: Tokens.labelSize
        font.weight: Tokens.weightSemiBold
        Accessible.ignored: true
    }
    TextLabel {
        id: networkText

        anchors.right: parent.right
        anchors.rightMargin: Tokens.space2
        anchors.verticalCenter: parent.verticalCenter
        visible: tag.network !== ""
        text: tag.network
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
        Accessible.ignored: true
    }
}
