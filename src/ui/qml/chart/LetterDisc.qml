// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// A compared station's letter on a disc of its color. Hollow, the letter that a
// station would take, which has no color yet.
Item {
    id: disc

    property int swatch: 0
    required property string letter
    property int size: Tokens.letterDiscSize
    property bool hollow: false

    implicitWidth: disc.size
    implicitHeight: disc.size
    Accessible.ignored: true

    Rectangle {
        objectName: "letterDisc"
        anchors.fill: parent
        radius: height / 2
        color: disc.hollow ? "transparent" : Tokens.seriesColor(disc.swatch, disc.letter)
        border.color: Tokens.outlineControl
        border.width: disc.hollow ? Tokens.outlineWidth : 0

        TextLabel {
            anchors.centerIn: parent
            text: disc.letter
            color: disc.hollow ? Tokens.textSecondary : Tokens.compareSlotText
            font.pixelSize: disc.size > Tokens.letterDiscSize ? Tokens.labelSize : Tokens.overlineSize
            font.weight: Tokens.weightSemiBold
            Accessible.ignored: true
        }
    }
}
