// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// How the drawer opens and closes (docs/gui-design.md §6.7): its card grows from
// the closed one's size to the panel's while the page, at its final size from the
// start, fades in toward the end; it folds back faster. A change of `open`
// meanwhile turns it round from where it is.
QtObject {
    id: motion

    required property bool open

    // The card's size, 0 the closed one's to 1 the panel's.
    property real growth: 0
    // The page's opacity, and how far it is to its place.
    property real pageOpacity: 0
    property real pageArrived: 0

    // A length on its way from the closed drawer's to the open one's.
    function between(closed: real, open: real): real {
        return closed + (open - closed) * motion.growth;
    }

    function settle() {
        const state = motion.open ? 1 : 0;
        motion.growth = state;
        motion.pageOpacity = state;
        motion.pageArrived = state;
    }

    onOpenChanged: {
        motion.opening.stop();
        motion.closing.stop();
        if (!Tokens.motion)
            motion.settle();
        else if (motion.open)
            motion.opening.start();
        else
            motion.closing.start();
    }
    Component.onCompleted: motion.settle()

    // With `to` alone: each starts from where the last left it.
    readonly property ParallelAnimation opening: ParallelAnimation {
        NumberAnimation {
            target: motion
            property: "growth"
            to: 1
            duration: Tokens.durationMedium
            easing.type: Tokens.easing
        }
        SequentialAnimation {
            PauseAnimation {
                // Never less than 0, not even while the tokens change.
                duration: Math.max(0, Tokens.durationMedium - Tokens.durationShort)
            }
            NumberAnimation {
                target: motion
                properties: "pageOpacity,pageArrived"
                to: 1
                duration: Tokens.durationShort
                easing.type: Tokens.easing
            }
        }
    }
    readonly property ParallelAnimation closing: ParallelAnimation {
        NumberAnimation {
            target: motion
            property: "growth"
            to: 0
            duration: Tokens.durationShort
            easing.type: Tokens.easing
        }
        SequentialAnimation {
            NumberAnimation {
                target: motion
                property: "pageOpacity"
                to: 0
                duration: Tokens.durationShort / 2
                easing.type: Tokens.easing
            }
            PropertyAction {
                target: motion
                property: "pageArrived"
                value: 0
            }
        }
    }
}
