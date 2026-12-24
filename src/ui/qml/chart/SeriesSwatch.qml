// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer.Design

// A series' line in little, beside its name: in its color
// (Tokens.seriesColor), and in two dashes when the chart dashes the line, so
// that it is told apart without its color.
Item {
    id: swatch

    required property color color
    required property bool dashed

    // Two dashes leave 2 px between them.
    readonly property real barWidth: swatch.dashed ? swatch.width / 2 - 1 : swatch.width

    implicitWidth: Tokens.swatchWidth
    implicitHeight: Tokens.swatchHeight
    Accessible.ignored: true

    component Bar: Rectangle {
        objectName: "swatchBar"
        width: swatch.barWidth
        height: swatch.height
        radius: 1
        color: swatch.color
    }

    Bar {}

    Bar {
        anchors.right: parent.right
        visible: swatch.dashed
    }
}
