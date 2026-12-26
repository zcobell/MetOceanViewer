// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The gridlines of a pane, one per value tick, across its plot, which this
// item fills. A line lies on whole device pixels, over the value's own: a
// series that runs along it covers it.
Item {
    id: grid

    required property ValueTickListModel valueTicks

    Accessible.ignored: true

    Repeater {
        model: grid.valueTicks

        delegate: Item {
            id: tick

            required y
            required property bool zeroLine

            width: grid.width

            Rectangle {
                objectName: "gridLine"
                y: DevicePixels.edge(tick.y, height, DevicePixels.ratioOf(grid)) - tick.y
                width: parent.width
                height: DevicePixels.thickness(Tokens.chartRuleWidth, DevicePixels.ratioOf(grid))
                color: tick.zeroLine ? Tokens.axisLine : Tokens.gridLine
            }
        }
    }
}
