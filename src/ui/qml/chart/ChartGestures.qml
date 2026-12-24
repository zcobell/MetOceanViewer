// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer

// The pointer on a chart (docs/chart-design.md §7.1), laid over the plots, as
// wide as they are and as high as their column: a hover moves the crosshair, a
// drag pans, and Ctrl (Cmd on macOS) with the wheel, or a pinch, zooms about
// the pointer. It draws nothing. The wheel alone and a drag up or down are not
// its own: they scroll the card around the chart.
Item {
    id: gestures

    required property Chart chart
    required property ChartSurface surface
    // Something that stands over the plots has the pointer: no crosshair.
    property bool covered: false

    // A button or a finger went down on the plots.
    signal pressed

    readonly property bool pointed: hover.hovered && !gestures.covered

    // The window stays where it is: something else moves it now.
    function stop() {
        motion.stop();
    }

    // A place or a length as a share of the plot's width.
    function share(x: real): real {
        return x / gestures.width;
    }

    function followPointer() {
        if (gestures.pointed)
            gestures.surface.setHover(gestures.share(hover.point.position.x));
        else
            gestures.surface.clearHover();
    }

    onPointedChanged: gestures.followPointer()
    onWidthChanged: gestures.followPointer()

    ChartMotion {
        id: motion

        objectName: "chartMotion"
        chart: gestures.chart
    }

    // Takes the press. Else the card under the chart would, and keep it from
    // the drag (RaisedSurface's pointerStop).
    MouseArea {
        anchors.fill: parent
        // A hand on a window that still runs holds it.
        onPressed: {
            motion.stop();
            gestures.pressed();
        }
    }

    HoverHandler {
        id: hover

        onPointChanged: gestures.followPointer()
    }

    DragHandler {
        id: drag

        target: null
        yAxis.enabled: false
        // Once it pans, the card's Flickable no longer takes it over; a second
        // finger still makes it a pinch.
        grabPermissions: PointerHandler.CanTakeOverFromItems | PointerHandler.CanTakeOverFromHandlersOfDifferentType | PointerHandler.ApprovesTakeOverByHandlersOfDifferentType
        onActiveChanged: {
            if (drag.active)
                motion.stop();
            else
                motion.fling(-gestures.share(drag.centroid.velocity.x));
        }
        onTranslationChanged: delta => gestures.chart.panBy(-gestures.share(delta.x))
        // No hover comes while a button is down: the crosshair goes along.
        onCentroidChanged: {
            if (drag.active && gestures.pointed)
                gestures.surface.setHover(gestures.share(drag.centroid.position.x));
        }
    }

    WheelHandler {
        id: wheel

        // Qt's Control is Cmd on macOS. Windows sends a touchpad's pinch as
        // this too.
        acceptedModifiers: Qt.ControlModifier
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        // A notch is 120: about a sixth of the window.
        onWheel: event => motion.zoomBy(Math.pow(1.0015, -event.angleDelta.y), gestures.share(wheel.point.position.x))
    }

    PinchHandler {
        id: pinch

        // Where the fingers' middle was. Not the handler's translation: for a
        // touchpad's pinch that counts from the window's corner.
        property real held: 0

        function follow() {
            const x = pinch.centroid.position.x;
            gestures.chart.panBy(-gestures.share(x - pinch.held));
            pinch.held = x;
        }

        target: null
        rotationAxis.enabled: false
        grabPermissions: PointerHandler.TakeOverForbidden
        onActiveChanged: {
            motion.stop();
            pinch.held = pinch.centroid.position.x;
        }
        onTranslationChanged: pinch.follow()
        onScaleChanged: delta => {
            pinch.follow();
            gestures.chart.zoomAt(gestures.share(pinch.held), 1 / delta);
        }
    }
}
