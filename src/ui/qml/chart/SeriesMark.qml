// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// What a series is known by beside its name: its letter on a disc in compare,
// else its line in little.
Item {
    id: mark

    // As in the models' rows.
    required property chartColor seriesColor
    required property int linePattern

    readonly property color ink: Tokens.seriesColor(mark.seriesColor)

    implicitWidth: mark.seriesColor.hasLetter ? Tokens.letterDiscSize : line.implicitWidth
    implicitHeight: mark.seriesColor.hasLetter ? Tokens.letterDiscSize : line.implicitHeight
    Accessible.ignored: true

    SeriesSwatch {
        id: line

        visible: !mark.seriesColor.hasLetter
        color: mark.ink
        linePattern: mark.linePattern
    }

    LetterDisc {
        visible: mark.seriesColor.hasLetter
        anchors.fill: parent
        letter: mark.seriesColor.letter
        ink: mark.ink
    }
}
