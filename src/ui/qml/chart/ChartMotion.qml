// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer

// Moves the window of `chart` on after the hand has let go, as the map's does:
// a turn of the wheel glides to its zoom (MapZoomer.qml), and a drag that is
// let go in motion runs out (MapView's flick). Places and lengths are shares
// of the plot's width. Neither fetches, and at an end of the span both just
// stop there.
QtObject {
    id: motion

    required property Chart chart
    readonly property bool moving: frames.running

    // The time constant of the glide, in seconds, as MapZoomer's.
    property real timeConstant: 0.08
    // How long a fling runs out, in seconds, and the share of its speed's
    // distance in one second that it covers in all, as MapView's.
    property real flingTime: 0.5
    property real flingReach: 0.2

    // What is still to come of the glide: the natural logarithm of its factor
    // (zero for none), and the place that keeps its time.
    property real zoomLeft: 0
    property real anchor: 0
    // The fling: how far it goes in all (zero for none), how far it has come,
    // and for how long it has run.
    property real reach: 0
    property real gone: 0
    property real age: 0

    // Makes the window `factor` times as wide about `at`, on top of what is
    // still to come of the glide.
    function zoomBy(factor: real, at: real) {
        motion.reach = 0;
        motion.zoomLeft += Math.log(factor);
        motion.anchor = at;
        frames.start();
    }

    // Lets the window go at `speed`, in plot widths a second.
    function fling(speed: real) {
        motion.stop();
        if (Math.abs(speed * motion.flingReach) < 0.002)
            return;
        motion.reach = speed * motion.flingReach;
        motion.gone = 0;
        motion.age = 0;
        frames.start();
    }

    // The window stays where it is.
    function stop() {
        motion.zoomLeft = 0;
        motion.reach = 0;
        frames.stop();
    }

    readonly property FrameAnimation frames: FrameAnimation {
        id: frames

        onTriggered: {
            if (motion.zoomLeft !== 0) {
                // The last small remainder in one step.
                const done = Math.abs(motion.zoomLeft) < 0.001;
                const step = done ? motion.zoomLeft : motion.zoomLeft * (1 - Math.exp(-frames.frameTime / motion.timeConstant));
                motion.zoomLeft = done ? 0 : motion.zoomLeft - step;
                motion.chart.zoomAt(motion.anchor, Math.exp(step));
            }
            if (motion.reach !== 0) {
                motion.age = Math.min(motion.age + frames.frameTime, motion.flingTime);
                const left = 1 - motion.age / motion.flingTime;
                const at = motion.reach * (1 - left * left);
                motion.chart.panBy(at - motion.gone);
                motion.gone = at;
                if (left === 0)
                    motion.reach = 0;
            }
            if (motion.zoomLeft === 0 && motion.reach === 0)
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
