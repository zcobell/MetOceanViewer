// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// What a series is known by beside its name: its letter on a disc in compare,
// else its line in little.
Item {
    id: key

    // As in the models' rows: Tokens.seriesColor.
    required property int swatch
    required property string letter
    required property bool predicted

    readonly property color ink: Tokens.seriesColor(key.swatch, key.letter)

    implicitWidth: key.letter === "" ? line.implicitWidth : Tokens.letterDiscSize
    implicitHeight: key.letter === "" ? line.implicitHeight : Tokens.letterDiscSize
    Accessible.ignored: true

    SeriesSwatch {
        id: line

        visible: key.letter === ""
        color: key.ink
        dashed: key.predicted
    }

    Rectangle {
        objectName: "letterDisc"
        visible: key.letter !== ""
        anchors.fill: parent
        radius: height / 2
        color: key.ink

        TextLabel {
            anchors.centerIn: parent
            text: key.letter
            color: Tokens.compareSlotText
            font.pixelSize: Tokens.overlineSize
            font.weight: Tokens.weightSemiBold
            Accessible.ignored: true
        }
    }
}
