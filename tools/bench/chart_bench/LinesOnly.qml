// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The lines of a chart without its axes, labels and crosshair: a LineLayer
// per pane of `surface`, which share the height.
Item {
    id: view

    required property Chart chart
    required property ChartSurface surface
    // For use by hand: the gestures are the whole chart's (ChartView), so these
    // lines have a drag and a wheel of their own.
    required property bool interactive

    readonly property int paneHeight: DevicePixels.whole(view.height / Math.max(1, panes.count), DevicePixels.ratioOf(view))
    // The labels' room is the axes', which the surface computes though nothing
    // shows them.
    readonly property surfaceGeometry room: ({
            widthPx: view.width,
            devicePixelRatio: DevicePixels.ratioOf(view),
            paneHeightsPx: [...Array(Math.max(1, panes.count)).keys()].map(() => view.paneHeight),
            timeLabelSpacingPx: 60,
            dayLabelSpacingPx: 60,
            monthLabelSpacingPx: 60,
            minValueSpacingPx: Tokens.chartValueSpacing,
            observedLinePx: Tokens.chartLineWidth,
            otherLinePx: Tokens.chartSecondaryLineWidth
        })

    onRoomChanged: view.surface.setGeometry(view.room)

    Binding {
        target: view.surface
        property: "active"
        value: view.visible
    }
    Component.onDestruction: view.surface.active = false

    DragHandler {
        id: drag

        property real last: 0

        enabled: view.interactive
        target: null
        onActiveChanged: drag.last = 0
        onActiveTranslationChanged: {
            view.chart.panBy((drag.last - drag.activeTranslation.x) / view.width);
            drag.last = drag.activeTranslation.x;
        }
    }

    WheelHandler {
        enabled: view.interactive
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: event => view.chart.zoomAt(event.x / view.width, Math.pow(1.0015, -event.angleDelta.y))
    }

    Column {
        Repeater {
            id: panes

            model: view.surface.panes

            LineLayer {
                required property int index

                surface: view.surface
                pane: index
                width: view.width
                height: view.paneHeight
            }
        }
    }
}
