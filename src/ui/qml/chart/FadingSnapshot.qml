// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// A picture of how a part of the window looked, over how it looks after a
// change, fading out: the same data in another form (docs/chart-design.md §7.1).
// One texture copy a change, and no second layout. It takes no input.
//
// It stands beside what it pictures, or further out, never inside: it shows
// from the frame that draws its texture on, and would be in its own picture. A
// texture that is read while it is drawn into is whatever the GPU has there:
// nothing on OpenGL, a pink box on Metal.
//
// The picture is taken as the next frame is drawn, and only then is the change
// made: one frame later than it was asked for.
ShaderEffectSource {
    id: snapshot

    // Makes `change` under a picture of `area` of `item`, which fades out in
    // `duration`; at once where nothing moves. `item` does not contain the
    // picture.
    function over(item: Item, area: rect, duration: int, change: var) {
        own.make();
        fade.stop();
        if (duration === 0 || !item.visible || area.width <= 0 || area.height <= 0) {
            change();
            return;
        }
        const place = snapshot.parent.mapFromItem(item, area.x, area.y);
        snapshot.x = place.x;
        snapshot.y = place.y;
        snapshot.width = area.width;
        snapshot.height = area.height;
        snapshot.sourceRect = area;
        snapshot.sourceItem = item;
        fade.duration = duration;
        own.change = change;
        snapshot.opacity = 1;
        snapshot.visible = true;
        snapshot.scheduleUpdate();
        noFrame.restart();
    }

    live: false
    visible: false

    QtObject {
        id: own

        // What is still to be made; null for nothing.
        property var change: null
        // The change whose picture the frame being drawn takes.
        property var pictured: null

        function makePictured() {
            if (own.pictured === own.change)
                own.make();
            own.pictured = null;
        }

        function make() {
            const change = own.change;
            if (!change)
                return;
            own.change = null;
            noFrame.stop();
            change();
            fade.start();
        }
    }

    // The picture is taken from the scene as this frame hands it to the render
    // thread, which is done by the time of the call. scheduledUpdateCompleted
    // comes from that thread, and QML leaks an object for each signal it handles
    // from another thread.
    Connections {
        target: snapshot.Window.window
        enabled: own.change !== null

        function onAfterAnimating() {
            own.pictured = own.change;
            Qt.callLater(own.makePictured);
        }
    }

    // A window that draws nothing takes no picture. The change is made all the
    // same.
    Timer {
        id: noFrame

        interval: Tokens.durationLong
        onTriggered: own.make()
    }

    NumberAnimation {
        id: fade

        target: snapshot
        property: "opacity"
        to: 0
        easing.type: Tokens.easing
        onFinished: {
            snapshot.visible = false;
            snapshot.sourceItem = null;
        }
    }
}
