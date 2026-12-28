// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The pointer on a chart (docs/chart-design.md §7.1), laid over the plots, as
// wide as they are and as high as their column: a hover moves the crosshair, a
// drag pans, and Ctrl (Cmd on macOS) with the wheel, or a pinch, zooms about
// the pointer. It draws nothing. A drag up or down is not its own, nor the wheel
// alone unless `wheelZooms`: they scroll the card around the chart.
Item {
    id: gestures

    required property Chart chart
    required property ChartSurface surface
    // Something that stands over the plots has the pointer: no crosshair.
    property bool covered: false
    // No key is needed with the wheel.
    property bool wheelZooms: false

    // A button or a finger went down on the plots.
    signal pressed

    readonly property bool pointed: hover.hovered && !gestures.covered && gestures.enabled
    // An eighth of a degree of the wheel makes the window this much narrower: a
    // notch, 120 of them, by about a sixth.
    readonly property real zoomPerAngle: 1.0015

    // The window stays where it is: something else moves it now.
    function stop() {
        motion.stop();
    }

    // The window glides to the whole span.
    function showWhole() {
        motion.showWhole(gestures.surface.window);
    }

    // A place or a length as a share of the plot's width.
    function share(x: real): real {
        return x / gestures.width;
    }

    // Only a hand takes the crosshair from the keyboard. Plots that move under
    // a pointer at rest (another gutter) do not, nor does a pill that leaves
    // it.
    function followPointer() {
        if (!gestures.pointed) {
            gestures.surface.clearHover();
            return;
        }
        const place = hover.point.scenePosition;
        const rests = place.x === hover.seen.x && place.y === hover.seen.y;
        if (rests && gestures.surface.cursor.keyed)
            return;
        hover.seen = place;
        gestures.surface.setHover(gestures.share(hover.point.position.x));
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
            drag.leftByPinch = false;
            gestures.pressed();
        }
    }

    HoverHandler {
        id: hover

        // Where in the window the pointer last had the crosshair.
        property point seen

        onPointChanged: gestures.followPointer()
    }

    // Runs while the hand moves.
    Timer {
        id: handMoves

        objectName: "handMoves"
        interval: Tokens.handRestTime
    }

    DragHandler {
        id: drag

        // At its last move, in plot widths a second.
        property real speed: 0
        // The finger that a pinch leaves behind: its way counts from its press,
        // the pinch's included.
        property bool leftByPinch: false

        target: null
        yAxis.enabled: false
        onActiveChanged: {
            if (drag.active)
                motion.stop();
        }
        // Let go: not when a second finger ends the drag. A hand that came to
        // rest leaves the window there, whatever the speed was before.
        onGrabChanged: (transition, point) => {
            if (transition === PointerDevice.UngrabExclusive && point.state === EventPoint.Released && handMoves.running)
                motion.fling(drag.speed);
        }
        onTranslationChanged: delta => {
            handMoves.restart();
            if (drag.leftByPinch)
                drag.leftByPinch = false;
            else
                gestures.chart.panBy(-gestures.share(delta.x));
        }
        onCentroidChanged: {
            if (!drag.active)
                return;
            drag.speed = -gestures.share(drag.centroid.velocity.x);
            // No hover comes while a button is down: the crosshair goes along.
            if (gestures.pointed)
                gestures.surface.setHover(gestures.share(drag.centroid.position.x));
        }
    }

    WheelHandler {
        id: wheel

        // Qt's Control is Cmd on macOS. Windows sends a touchpad's pinch as
        // this too.
        acceptedModifiers: gestures.wheelZooms ? Qt.KeyboardModifierMask : Qt.ControlModifier
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: event => motion.zoomBy(Math.pow(gestures.zoomPerAngle, -event.angleDelta.y), gestures.share(wheel.point.position.x))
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
        // The first finger is the MouseArea's or the drag's by then.
        grabPermissions: PointerHandler.CanTakeOverFromAnything
        onActiveChanged: {
            motion.stop();
            drag.leftByPinch = !pinch.active;
            pinch.held = pinch.centroid.position.x;
        }
        onTranslationChanged: pinch.follow()
        onScaleChanged: delta => {
            pinch.follow();
            gestures.chart.zoomAt(gestures.share(pinch.held), 1 / delta);
        }
    }
}
