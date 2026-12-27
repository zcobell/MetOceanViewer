// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The whole range in little, under the plots of the expanded chart and as wide
// as they are (docs/chart-design.md §7.2): the first pane's lines, the dates,
// and the window as a band. A drag of the band pans, one of a handle moves that
// end of the window, and a press beside the band brings its middle there, to be
// dragged on. It is for the pointer alone: the chart's keys and the table's
// zoom do the same.
//
// It draws what the last frame of `surface` has: a ChartView with `hasOverview`
// shows that surface, which makes the frames. A pan moves the band and draws
// nothing anew.
Item {
    id: brush

    // What a press takes hold of: an end of the window, or all of it.
    enum Part {
        Start,
        Band,
        End
    }

    required property Chart chart
    required property ChartSurface surface

    // The hand has the window from here on.
    signal grabbed

    implicitHeight: Tokens.overviewHeight + Math.ceil(dateMetrics.height)
    // The chart's description names the window.
    Accessible.ignored: true

    QtObject {
        id: own

        readonly property chartWindow shown: brush.surface.window
        readonly property real msPerPixel: (own.shown.spanEndMs - own.shown.spanStartMs) / brush.width
        // The window's ends, in pixels.
        readonly property real start: (own.shown.startMs - own.shown.spanStartMs) / own.msPerPixel
        readonly property real end: (own.shown.endMs - own.shown.spanStartMs) / own.msPerPixel

        function timeAt(x: real): real {
            return Math.round(own.shown.spanStartMs + x * own.msPerPixel);
        }
    }

    FontMetrics {
        id: dateMetrics

        font.pixelSize: Tokens.captionSize
        font.weight: Tokens.weightSemiBold
    }

    // What of the range the window leaves out.
    component Shade: Rectangle {
        height: strip.height
        color: Tokens.surfaceSolid
        opacity: Tokens.overviewShadeOpacity
    }

    component Handle: Rectangle {
        y: (strip.height - height) / 2
        width: Tokens.brushHandleWidth
        height: Tokens.brushHandleHeight
        radius: Tokens.brushHandleRadius
        color: Tokens.textAccent
    }

    Rectangle {
        id: strip

        objectName: "overviewStrip"
        width: brush.width
        height: Tokens.overviewHeight
        color: Tokens.surfaceSunken

        LineLayer {
            objectName: "overviewLines"
            // Clear of the band's border.
            y: Tokens.space1
            width: strip.width
            height: strip.height - 2 * y
            surface: brush.surface
            overview: true
        }

        Shade {
            width: own.start
        }
        Shade {
            x: own.end
            width: strip.width - own.end
        }

        Rectangle {
            objectName: "brushBand"
            // A short window in a long range is still to be seen.
            x: own.start
            width: Math.max(2 * border.width, own.end - own.start)
            height: strip.height
            color: Tokens.accentSoft
            border.color: Tokens.textAccent
            border.width: Tokens.brushBorderWidth
        }

        // On the band's ends, or side by side about a short one.
        Handle {
            objectName: "brushStart"
            x: Math.min(own.start, (own.start + own.end - width) / 2 - 1) - width / 2
        }
        Handle {
            objectName: "brushEnd"
            x: Math.max(own.end, (own.start + own.end + width) / 2 + 1) - width / 2
        }

        MouseArea {
            id: hand

            // How near a handle's middle is on it: a target of 24.
            readonly property real reach: Tokens.space3
            // What the press took hold of, and how far from its end of the
            // window: the band's is the start.
            property int held: OverviewBrush.Band
            property real hold: 0

            // The handles leave the band a third of itself.
            function partAt(x: real): int {
                const inside = Math.min(hand.reach, (own.end - own.start) / 3);
                if (x > own.start - hand.reach && x < own.start + inside)
                    return OverviewBrush.Start;
                if (x > own.end - inside && x < own.end + hand.reach)
                    return OverviewBrush.End;
                return OverviewBrush.Band;
            }

            // Moves what is held to `x`. By times, not by steps: the band may
            // be a frame behind.
            function follow(x: real) {
                const time = own.timeAt(x - hand.hold);
                if (hand.held === OverviewBrush.Start)
                    brush.chart.setWindowStart(time);
                else if (hand.held === OverviewBrush.End)
                    brush.chart.setWindowEnd(time);
                else
                    brush.chart.panStartTo(time);
            }

            objectName: "brushHand"
            anchors.fill: parent
            // At the range's ends the handles stand half outside.
            anchors.leftMargin: -hand.reach
            anchors.rightMargin: -hand.reach
            hoverEnabled: true
            cursorShape: (hand.pressed ? hand.held : hand.partAt(hand.mouseX - hand.reach)) === OverviewBrush.Band ? Qt.ArrowCursor : Qt.SizeHorCursor
            // The place is the event's: a finger was nowhere before its press,
            // and mouseX still has the last one's.
            onPressed: mouse => {
                const at = mouse.x - hand.reach;
                brush.grabbed();
                hand.held = hand.partAt(at);
                hand.hold = at - (hand.held === OverviewBrush.End ? own.end : own.start);
                if (hand.held === OverviewBrush.Band && (at < own.start || at > own.end)) {
                    hand.hold = (own.end - own.start) / 2;
                    hand.follow(at);
                }
            }
            onPositionChanged: mouse => {
                if (hand.pressed)
                    hand.follow(mouse.x - hand.reach);
            }
        }
    }

    Repeater {
        model: brush.surface.overviewDates

        // Under its place, so at the range's ends partly beside the strip.
        delegate: NumberLabel {
            required property overviewDate modelData

            objectName: "overviewDate"
            x: Math.round(modelData.x - width / 2)
            y: brush.height - height
            text: modelData.label
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            font.weight: Tokens.weightSemiBold
            Accessible.ignored: true
        }
    }
}
