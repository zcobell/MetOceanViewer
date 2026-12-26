// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The compared stations' letters at their lines' ends, for one pane of a chart
// (docs/chart-design.md §7.3): a disc a line in the column right of the plot,
// and a leader from the line's end to it. ChartSurface::letters says where, so
// that no two discs meet. Laid over the plot, whose width it has; the column
// (Tokens.letterColumnWidth) lies past its right edge.
Item {
    id: letters

    required property ChartSurface surface
    // The pane, a row of surface.panes.
    required property int pane

    Repeater {
        model: letters.surface.letters

        delegate: Item {
            id: mark

            required property int pane
            required property int swatch
            required property string letter
            required property real discY
            required property bool leaderShown
            required property real leaderX
            required property real leaderY

            // From the line's end to the disc's edge.
            readonly property real run: disc.x - mark.leaderX
            readonly property real rise: mark.discY - mark.leaderY

            anchors.fill: parent
            visible: mark.pane === letters.pane

            Rectangle {
                objectName: "letterLeader"
                visible: mark.leaderShown
                x: mark.leaderX
                y: mark.leaderY - height / 2
                width: Math.hypot(mark.run, mark.rise)
                height: Tokens.letterLeaderWidth
                transformOrigin: Item.Left
                rotation: Math.atan2(mark.rise, mark.run) * 180 / Math.PI
                antialiasing: true
                color: Tokens.seriesColor(mark.swatch, mark.letter)
            }

            SeriesMark {
                id: disc

                objectName: "endLetter"
                x: letters.width + Tokens.letterColumnWidth - width
                y: mark.discY - height / 2
                swatch: mark.swatch
                letter: mark.letter
                predicted: false
            }
        }
    }
}
