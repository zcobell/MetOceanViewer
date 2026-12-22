// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtLocation

// Zooms `map` smoothly about a point (the wheel's, or the middle for the
// buttons and keys): each frame closes part of the way to the target zoom
// level, so a step glides instead of jumping, and steps that come before
// the last has settled add to its target. The coordinate under the anchor
// stays under it; a pan meanwhile (a drag) composes with the zoom, as each
// frame takes the coordinate under the anchor afresh.
QtObject {
    id: zoomer

    required property Map map
    // The time constant of the glide, in seconds: after it, about two
    // thirds of the way are gone, and the zoom settles in about three.
    property real timeConstant: 0.08

    // The zoom level the glide heads for.
    property real target: 0
    // The point of the map, in its pixels, that keeps its coordinate.
    property point anchor
    readonly property bool zooming: frames.running

    // Zooms in by `levels` (out when negative) about `at`, from the target
    // of a glide under way.
    function zoomBy(levels: real, at: point) {
        const from = frames.running ? zoomer.target : zoomer.map.zoomLevel;
        zoomer.target = Math.min(Math.max(from + levels, zoomer.map.minimumZoomLevel), zoomer.map.maximumZoomLevel);
        zoomer.anchor = at;
        frames.start();
    }

    // Stops the glide where it is (a flight takes over the camera).
    function stop() {
        frames.stop();
    }

    readonly property FrameAnimation frames: FrameAnimation {
        onTriggered: {
            const map = zoomer.map;
            const left = zoomer.target - map.zoomLevel;
            // The last small remainder in one step: the glide ends exactly
            // on the target.
            const done = Math.abs(left) < 0.002;
            const step = done ? left : left * (1 - Math.exp(-zoomer.frames.frameTime / zoomer.timeConstant));
            const at = map.toCoordinate(zoomer.anchor, false);
            map.zoomLevel += step;
            map.alignCoordinateToPoint(at, zoomer.anchor);
            if (done)
                zoomer.frames.stop();
        }
    }
}
