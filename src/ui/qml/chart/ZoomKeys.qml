// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer

// The keys that zoom a chart's window: + (or =) and −, by the step of the map's
// keys, and 0 for the whole range (docs/chart-design.md §7.5). The chart has
// them (ChartKeys), and the table in its place (ChartTable).
QtObject {
    id: keys

    required property Chart chart
    // It says the new window (announceWindow).
    required property ChartSurface surface
    // What stays where it is, as a share of the window.
    property real about: 0.5

    // Does what `key` asks; whether it is one of these.
    function press(key: int): bool {
        switch (key) {
        case Qt.Key_Plus:
        case Qt.Key_Equal:
            keys.chart.zoomAt(keys.about, 0.5);
            break;
        case Qt.Key_Minus:
            keys.chart.zoomAt(keys.about, 2);
            break;
        case Qt.Key_0:
            keys.chart.resetZoom();
            break;
        default:
            return false;
        }
        // The description follows at once, not when a drag would have ended.
        keys.chart.describeNow();
        keys.surface.announceWindow();
        return true;
    }
}
