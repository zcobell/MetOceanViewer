// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The keys of a chart that has the focus (docs/chart-design.md §7.5). The
// Keyboard shortcuts dialog lists them (ShortcutsDialog.chartKeys): keep it in
// step. Enter, which opens the expanded chart, is the Details panel's
// (DetailsPanel.qml).
QtObject {
    id: keys

    required property Chart chart
    required property ChartSurface surface
    required property real plotWidth
    // The panes, where they may scroll.
    required property Flickable panes

    // Does what `key` asks; whether it is one of the chart's. One with Ctrl,
    // Alt or Meta is a shortcut's, left to it.
    function press(key: int, modifiers: int): bool {
        if ((modifiers & ~(Qt.ShiftModifier | Qt.KeypadModifier)) !== 0)
            return false;
        const byTick = (modifiers & Qt.ShiftModifier) !== 0;
        return keys.moveCrosshair(key, byTick) || keys.moveWindow(key) || keys.scrollPanes(key);
    }

    // By the least height of a pane, as far as there are any. Where they all
    // show, the keys are another's.
    function scrollPanes(key: int): bool {
        if (!keys.panes.interactive || (key !== Qt.Key_Up && key !== Qt.Key_Down))
            return false;
        const by = key === Qt.Key_Up ? -Tokens.chartSharedPaneMinHeight : Tokens.chartSharedPaneMinHeight;
        keys.panes.contentY = Math.max(0, Math.min(keys.panes.contentY + by, keys.panes.contentHeight - keys.panes.height));
        return true;
    }

    function moveCrosshair(key: int, byTick: bool): bool {
        switch (key) {
        case Qt.Key_Left:
        case Qt.Key_Right:
            const way = key === Qt.Key_Left ? -1 : 1;
            if (byTick)
                keys.surface.stepCursorByTick(way);
            else
                keys.surface.stepCursor(way);
            return true;
        case Qt.Key_Escape:
            return keys.surface.clearKeyedCursor();
        }
        return false;
    }

    function moveWindow(key: int): bool {
        switch (key) {
        case Qt.Key_Plus:
        case Qt.Key_Equal:
            keys.zoomBy(0.5);
            break;
        case Qt.Key_Minus:
            keys.zoomBy(2);
            break;
        case Qt.Key_0:
            keys.chart.resetZoom();
            break;
        case Qt.Key_PageUp:
            keys.chart.panBy(-0.5);
            break;
        case Qt.Key_PageDown:
            keys.chart.panBy(0.5);
            break;
        case Qt.Key_Home:
            keys.chart.panToStart();
            break;
        case Qt.Key_End:
            keys.chart.panToEnd();
            break;
        default:
            return false;
        }
        // The description follows at once, not when a drag would have ended.
        keys.chart.describeNow();
        keys.surface.announceWindow();
        return true;
    }

    // About the crosshair, else about the middle. By the step of the map's
    // keys, in one go.
    function zoomBy(factor: real) {
        const cursor = keys.surface.cursor;
        keys.chart.zoomAt(cursor.shown ? cursor.x / keys.plotWidth : 0.5, factor);
    }
}
