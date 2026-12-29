// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// How a row of the user's own comes and goes (docs/gui-design.md §6.7): a
// project's in the Data panel, a compared station's. A new one fades in. One the
// user removes fades out in its place and is then `removed`: the rows under it
// move up once.
//
//     RowMotion { id: motion; item: row; onRemoved: layers.remove(row.index) }
QtObject {
    id: motion

    required property Item item

    // It has faded out: take it out of the model.
    signal removed

    // Removes the row. Asked again while it fades, it goes at once.
    function remove() {
        if (Tokens.motion && !motion.fadeOut.running) {
            motion.fadeIn.stop();
            motion.fadeOut.start();
            return;
        }
        motion.fadeOut.stop();
        motion.removed();
    }

    readonly property NumberAnimation fadeIn: NumberAnimation {
        target: motion.item
        property: "opacity"
        to: 1
        duration: Tokens.durationMedium
        easing.type: Tokens.easing
    }

    readonly property NumberAnimation fadeOut: NumberAnimation {
        target: motion.item
        property: "opacity"
        to: 0
        duration: Tokens.durationShort
        easing.type: Tokens.easing
        onFinished: motion.removed()
    }

    Component.onCompleted: {
        if (!Tokens.motion)
            return;
        motion.item.opacity = 0;
        motion.fadeIn.start();
    }
}
