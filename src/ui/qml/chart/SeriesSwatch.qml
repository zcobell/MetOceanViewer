// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer.Design

// A series' line in little, beside its name: in its color
// (Tokens.seriesColor), and in the bars of its pattern, so that it is told
// apart without its color.
Row {
    id: swatch

    required property color color
    // A view::LinePattern, as the models have it.
    required property int linePattern

    spacing: Tokens.swatchGap
    Accessible.ignored: true

    Repeater {
        model: Tokens.swatchBars[swatch.linePattern]

        Rectangle {
            objectName: "swatchBar"
            width: Tokens.swatchBarWidths[swatch.linePattern]
            height: Tokens.swatchHeight
            radius: 1
            color: swatch.color
        }
    }
}
