// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// Moves the window of `chart` on after the hand has let go, as the map's does:
// a turn of the wheel glides to its zoom (MapZoomer.qml), as the zoom pill does
// to the whole span, and a drag that is let go in motion runs out (MapView's
// flick). One of them at a time: each ends the other. Places and lengths are
// shares of the plot's width. Neither fetches, and at an end of the span both
// just stop there.
QtObject {
    id: motion

    required property Chart chart
    readonly property bool moving: frames.running

    // How long a fling runs out, in seconds, and the share of its speed's
    // distance in one second that it covers in all: Qt 6.11.3's MapView.qml,
    // flickAnimation (500 ms, velocity / 500 * 100).
    readonly property real flingTime: 0.5
    readonly property real flingReach: 0.2
    // A fling over less of the plot is none: under a pixel in the panel.
    readonly property real leastFling: 0.002
    // The last of a glide's logarithm, gone in one step: a tenth of a percent.
    readonly property real leastZoom: 0.001

    // The state.
    readonly property QtObject state: QtObject {
        id: own

        // What is still to come of the glide: the natural logarithm of its
        // factor (zero for none), and the place that keeps its time.
        property real zoomLeft: 0
        property real anchor: 0
        // The glide ends at the whole span.
        property bool toWhole: false
        // The fling: how far it goes in all (zero for none), how far it has
        // come, and for how long it has run.
        property real flingDistance: 0
        property real flingCovered: 0
        property real flingAge: 0
    }

    // Makes the window `factor` times as wide about `at`, on top of what is
    // still to come of the glide.
    function zoomBy(factor: real, at: real) {
        own.flingDistance = 0;
        own.toWhole = false;
        own.zoomLeft += Math.log(factor);
        own.anchor = at;
        frames.start();
    }

    // Glides from `shown` to the whole span: a zoom out about the one place
    // that the two have at the same share of their widths.
    function showWhole(shown: chartWindow) {
        motion.stop();
        const span = shown.spanEndMs - shown.spanStartMs;
        const share = (shown.endMs - shown.startMs) / span;
        if (!Tokens.motion || !(share < 1)) {
            motion.chart.resetZoom();
            return;
        }
        motion.zoomBy(1 / share, (shown.startMs - shown.spanStartMs) / span / (1 - share));
        own.toWhole = true;
    }

    // Lets the window go at `speed`, in plot widths a second.
    function fling(speed: real) {
        motion.stop();
        const distance = speed * motion.flingReach;
        if (Math.abs(distance) < motion.leastFling)
            return;
        own.flingDistance = distance;
        own.flingCovered = 0;
        own.flingAge = 0;
        frames.start();
    }

    // The window stays where it is.
    function stop() {
        own.zoomLeft = 0;
        own.toWhole = false;
        own.flingDistance = 0;
        frames.stop();
    }

    // What the two do in a frame of `seconds`.
    function glide(seconds: real) {
        const last = Math.abs(own.zoomLeft) < motion.leastZoom;
        const step = last ? own.zoomLeft : own.zoomLeft * (1 - Math.exp(-seconds * 1000 / Tokens.glideTimeConstant));
        own.zoomLeft = last ? 0 : own.zoomLeft - step;
        // The steps' roundings add up, and the whole span is no zoom at all.
        if (last && own.toWhole)
            motion.chart.resetZoom();
        else
            motion.chart.zoomAt(own.anchor, Math.exp(step));
    }
    function runOut(seconds: real) {
        own.flingAge = Math.min(own.flingAge + seconds, motion.flingTime);
        const left = 1 - own.flingAge / motion.flingTime;
        const covered = own.flingDistance * (1 - left * left);
        motion.chart.panBy(covered - own.flingCovered);
        own.flingCovered = covered;
        if (left === 0)
            own.flingDistance = 0;
    }

    readonly property FrameAnimation frames: FrameAnimation {
        id: frames

        onTriggered: {
            if (own.zoomLeft !== 0)
                motion.glide(frames.frameTime);
            else if (own.flingDistance !== 0)
                motion.runOut(frames.frameTime);
            if (own.zoomLeft === 0 && own.flingDistance === 0)
                frames.stop();
        }
    }

    // What moved was the window of the content before.
    readonly property Connections watcher: Connections {
        target: motion.chart

        function onContentChanged() {
            motion.stop();
        }
    }
}
