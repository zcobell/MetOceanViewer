// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The time axis under the last pane: its line, a mark and a label per time
// tick, days in semibold, and the zone's name at the left, under the value
// labels. While `labelsNow` the label "Now" stands among them, under the line
// at now, in place of any it would touch. While `flagsCursor` a flag has the
// time under the crosshair, in place of those: where they stand does not depend
// on it, so they come back as they were.
Item {
    id: axis

    required property ChartSurface surface
    // Where the plots begin, and their width.
    required property real gutter
    required property real plotWidth
    required property bool labelsNow
    required property bool flagsCursor

    // What the zone's name asks of the gutter. The names on both sides of a
    // clock change may be cut off ("UTC−05:00/UTC−04:00"), one name never: it
    // would read as another zone's.
    readonly property real zoneWidth: zone.text.includes("/") ? Math.min(zone.implicitWidth, Tokens.chartZoneMaxWidth) : zone.implicitWidth
    // The labels' bottom, 1 px clear of what stands under the axis.
    readonly property real labelBottom: axis.height - 1

    // The surface knows where the labels may stand, and QML how wide they are.
    function placeLabels() {
        const widths = [];
        for (let i = 0; i < ticks.count; ++i)
            widths.push((ticks.itemAt(i) as TimeLabel).labelWidth);
        const places = axis.surface.placeTimeLabels({
            widthsPx: widths,
            gapPx: Tokens.space2,
            nowWidthPx: axis.labelsNow ? now.implicitWidth : 0
        });
        for (let i = 0; i < ticks.count; ++i)
            (ticks.itemAt(i) as TimeLabel).place = places.ticks[i];
        now.place = places.now;
    }

    // Whether the flag takes the place of a label `width` wide about `center`.
    function flagged(center: real, width: real): bool {
        return flag.visible && Math.abs(center - flag.x - flag.width / 2) < (width + flag.width) / 2 + Tokens.space1;
    }

    component TimeLabel: Item {
        id: tick

        required x
        required property string label
        required property bool namesDate
        readonly property real labelWidth: text.implicitWidth
        property timeLabelPlace place

        Rectangle {
            objectName: "timeMark"
            x: DevicePixels.edge(tick.x, width, Screen.devicePixelRatio) - tick.x
            width: DevicePixels.thickness(Tokens.chartRuleWidth, Screen.devicePixelRatio)
            height: Tokens.chartTickLength
            color: Tokens.axisLine
        }

        NumberLabel {
            id: text

            objectName: "timeLabel"
            x: Math.round(tick.x + tick.place.shiftPx - width / 2) - tick.x
            y: axis.labelBottom - height
            visible: tick.place.shown && !axis.flagged(tick.x + tick.place.shiftPx, width)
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
        // The minute moves now without a new drawing.
        function onNowChanged() {
            axis.placeLabels();
        }
    }
    onLabelsNowChanged: axis.placeLabels()

    TextLabel {
        id: zone

        objectName: "zoneLabel"
        y: axis.labelBottom - height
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
            height: DevicePixels.thickness(Tokens.chartRuleWidth, Screen.devicePixelRatio)
            color: Tokens.axisLine
        }

        Repeater {
            id: ticks

            model: axis.surface.ticks

            delegate: TimeLabel {
                height: plot.height
            }
        }

        TextLabel {
            id: now

            property timeLabelPlace place

            objectName: "nowAxisLabel"
            x: Math.round(axis.surface.now.x + now.place.shiftPx - width / 2)
            y: axis.labelBottom - height
            visible: now.place.shown && !axis.flagged(axis.surface.now.x + now.place.shiftPx, width)
            text: qsTr("Now")
            color: Tokens.textPrimary
            font.pixelSize: Tokens.captionSize
            font.weight: Tokens.weightMedium
            Accessible.ignored: true
        }

        // Under the crosshair, or as near to it as the plot's ends allow.
        Rectangle {
            id: flag

            objectName: "timeFlag"
            visible: axis.flagsCursor && axis.surface.cursor.shown
            x: Math.max(0, Math.min(Math.round(axis.surface.cursor.x - width / 2), axis.plotWidth - width))
            y: axis.height - height
            width: Math.ceil(flagText.implicitWidth) + 2 * Tokens.space2
            height: axis.height - DevicePixels.thickness(Tokens.chartRuleWidth, Screen.devicePixelRatio)
            radius: Tokens.radiusSmall
            color: Tokens.surfaceSelected
            border.color: Tokens.outlineStrong
            border.width: Tokens.outlineWidth

            NumberLabel {
                id: flagText

                objectName: "timeFlagText"
                anchors.centerIn: parent
                text: axis.surface.cursor.timeText
                font.pixelSize: Tokens.captionSize
                font.weight: Tokens.weightSemiBold
                Accessible.ignored: true
            }
        }
    }
}
