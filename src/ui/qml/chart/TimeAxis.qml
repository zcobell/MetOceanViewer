// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The time axis under the last pane: its line, a mark and a label per time
// tick, days in semibold, and the zone's name at the left, under the value
// labels.
Item {
    id: axis

    required property ChartSurface surface
    // Where the plots begin.
    required property real gutter

    readonly property real plotWidth: axis.width - axis.gutter
    // What the zone's name asks of the gutter.
    readonly property real zoneWidth: Math.min(zone.implicitWidth, axis.zoneMaxWidth)
    // "CST/CDT" fits; the rare "UTC−05:00/UTC−04:00" is cut off.
    readonly property real zoneMaxWidth: 60

    // A label keeps inside the plot's ends. One that has to move for that, and
    // would then touch the next one, is left out: the next one stands on its
    // tick.
    function placeLabels() {
        for (let i = 0; i < ticks.count; ++i) {
            const tick = ticks.itemAt(i) as TimeLabel;
            const half = tick.labelWidth / 2;
            tick.shift = Math.max(half, Math.min(axis.plotWidth - half, tick.x)) - tick.x;
        }
        for (let i = 0; i < ticks.count; ++i) {
            const tick = ticks.itemAt(i) as TimeLabel;
            const next = ticks.itemAt(tick.shift > 0 ? i + 1 : i - 1) as TimeLabel;
            const apart = next === null ? Infinity : Math.abs(next.x + next.shift - tick.x - tick.shift);
            tick.fits = tick.shift === 0 || apart >= (tick.labelWidth + (next?.labelWidth ?? 0)) / 2 + Tokens.space2;
        }
    }

    component TimeLabel: Item {
        id: tick

        required x
        required property string label
        required property bool namesDate
        readonly property real labelWidth: text.implicitWidth
        property real shift: 0
        property bool fits: true

        Rectangle {
            objectName: "timeMark"
            x: Math.round((tick.x - width / 2) * Screen.devicePixelRatio) / Screen.devicePixelRatio - tick.x
            width: Tokens.chartRuleWidth
            height: Tokens.chartTickLength
            color: Tokens.axisLine
        }

        NumberLabel {
            id: text

            objectName: "timeLabel"
            x: Math.round(tick.x + tick.shift - width / 2) - tick.x
            y: tick.height - height - 1
            visible: tick.fits
            text: tick.label
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            font.weight: tick.namesDate ? Tokens.weightSemiBold : Tokens.weightRegular
            Accessible.ignored: true
        }
    }

    implicitHeight: Tokens.chartAxisHeight
    // The chart's description names the window and the zone.
    Accessible.ignored: true
    Component.onCompleted: axis.placeLabels()

    Connections {
        target: axis.surface

        function onDrawingChanged() {
            axis.placeLabels();
        }
    }

    TextLabel {
        id: zone

        objectName: "zoneLabel"
        y: axis.height - height - 1
        width: axis.zoneWidth
        text: axis.surface.zoneText
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
        font.weight: Tokens.weightMedium
        Accessible.ignored: true
    }

    Item {
        id: plot

        x: axis.gutter
        width: axis.plotWidth
        height: axis.height

        Rectangle {
            objectName: "axisLine"
            width: parent.width
            height: Tokens.chartRuleWidth
            color: Tokens.axisLine
        }

        Repeater {
            id: ticks

            model: axis.surface.ticks

            delegate: TimeLabel {
                height: plot.height
            }
        }
    }
}
