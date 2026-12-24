// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// A series' line in little, beside its name: in its color
// (Tokens.seriesColor), and in two dashes when the chart dashes the line, so
// that it is told apart without its color.
Item {
    id: swatch

    required property color color
    required property bool dashed

    implicitWidth: Tokens.swatchWidth
    implicitHeight: Tokens.swatchHeight
    Accessible.ignored: true

    Rectangle {
        width: swatch.dashed ? Tokens.swatchWidth / 2 - 1 : swatch.width
        height: swatch.height
        radius: 1
        color: swatch.color
    }

    Rectangle {
        anchors.right: parent.right
        visible: swatch.dashed
        width: Tokens.swatchWidth / 2 - 1
        height: swatch.height
        radius: 1
        color: swatch.color
    }
}
