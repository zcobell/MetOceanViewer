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

    required property ChartSurface surface

    readonly property int paneHeight: DevicePixels.whole(view.height / Math.max(1, panes.count), Screen.devicePixelRatio)
    // The labels' room is the axes', which the surface computes though nothing
    // shows them.
    readonly property surfaceGeometry room: ({
            widthPx: view.width,
            devicePixelRatio: Screen.devicePixelRatio,
            paneHeightsPx: [...Array(Math.max(1, panes.count)).keys()].map(() => view.paneHeight),
            timeLabelSpacingPx: 60,
            dayLabelSpacingPx: 60,
            monthLabelSpacingPx: 60,
            minValueSpacingPx: Tokens.chartValueSpacing,
            minDashedSwingPx: Tokens.chartMinDashedSwing
        })

    onRoomChanged: view.surface.setGeometry(view.room)

    Binding {
        target: view.surface
        property: "active"
        value: view.visible
    }
    Component.onDestruction: view.surface.active = false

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
