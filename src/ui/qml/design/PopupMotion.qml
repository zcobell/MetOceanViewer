// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// How a popup comes and goes (docs/gui-design.md §6.7): it grows out of the
// control it opens from, or about its own center or corner, and fades out.
//
//     readonly property PopupMotion motion: PopupMotion { popup: control }
//
// It is drawn only. The popup opens and closes at once, as without motion, so
// its focus, its keys, `opened`, `visible` and what toggle() asks never wait,
// as they would for Qt's own enter and exit transitions. What fades out is a
// picture of it (Leaving). Opened again meanwhile, it goes on from where the
// picture was.
QtObject {
    id: motion

    enum Origin {
        // The corner at the control it opens from (its parent), and out of it.
        Opener,
        Center,
        TopRight
    }

    required property T.Popup popup
    property int from: PopupMotion.Opener
    // It has a scrim, whose color goes through scrimNow().
    property bool dims: false

    // 0 as it opens, 1 at its place and size.
    property real arrived: 1
    readonly property real scaleNow: 1 - 0.04 * (1 - motion.arrived)
    // How far the scrim is in.
    property real dimmed: 1
    // What fades out now, null for nothing.
    property Leaving picture: null

    // The popup's own item, which holds its background and content.
    readonly property Item face: motion.popup.contentItem?.parent ?? null

    // Where the popup stands beside its opener, in whose coordinates its place
    // is: under, over, right or left of it.
    readonly property real openerWidth: motion.popup.parent?.width ?? 0
    readonly property real openerHeight: motion.popup.parent?.height ?? 0
    readonly property bool under: motion.popup.y >= motion.openerHeight
    readonly property bool over: motion.popup.y + motion.popup.height <= 0
    readonly property bool beside: !motion.under && !motion.over
    readonly property bool onTheRight: motion.beside && motion.popup.x >= motion.openerWidth
    readonly property bool onTheLeft: motion.beside && motion.popup.x + motion.popup.width <= 0

    // The point it grows about, in the popup.
    readonly property point origin: {
        const width = motion.popup.width;
        const height = motion.popup.height;
        if (motion.from === PopupMotion.Center)
            return Qt.point(width / 2, height / 2);
        if (motion.from === PopupMotion.TopRight)
            return Qt.point(width, 0);
        // The nearer of its corners to the opener's.
        const right = Math.abs(motion.popup.x + width - motion.openerWidth) < Math.abs(motion.popup.x);
        const bottom = Math.abs(motion.popup.y + height - motion.openerHeight) < Math.abs(motion.popup.y);
        return Qt.point(motion.onTheLeft || (!motion.onTheRight && right) ? width : 0, motion.over || (!motion.under && bottom) ? height : 0);
    }
    // Where it comes from, relative to its place.
    readonly property point away: {
        const step = Tokens.space2;
        if (motion.from !== PopupMotion.Opener)
            return Qt.point(0, 0);
        return Qt.point(motion.onTheRight ? -step : motion.onTheLeft ? step : 0, motion.under ? -step : motion.over ? step : 0);
    }
    readonly property point shiftNow: Qt.point(motion.away.x * (1 - motion.arrived), motion.away.y * (1 - motion.arrived))

    function scrimNow(scrim: color): color {
        return Qt.alpha(scrim, scrim.a * motion.dimmed);
    }

    // The popup's item is back in the overlay. Qt gives an item the overlay's
    // window only if it has none. This one still had the picture's window,
    // which goes with the picture, so it enters once more, without the picture.
    function discardPicture() {
        if (!motion.picture)
            return;
        motion.picture.face = null;
        motion.picture.destroy();
        motion.picture = null;
        const overlay = motion.face.parent;
        motion.face.parent = null;
        motion.face.parent = overlay;
    }

    // On the popup's item beside what Qt sets there: Qt places the popup by the
    // item's own scale and position.
    readonly property Scale grown: Scale {
        origin.x: motion.origin.x
        origin.y: motion.origin.y
        xScale: motion.scaleNow
        yScale: motion.scaleNow
    }
    readonly property Translate moved: Translate {
        x: motion.shiftNow.x
        y: motion.shiftNow.y
    }

    // With `to` alone: it starts from where each is.
    readonly property ParallelAnimation arriving: ParallelAnimation {
        NumberAnimation {
            target: motion.popup
            property: "opacity"
            to: 1
            duration: Tokens.durationShort
            easing.type: Tokens.easing
        }
        NumberAnimation {
            target: motion
            properties: "arrived,dimmed"
            to: 1
            duration: Tokens.durationMedium
            easing.type: Tokens.easing
        }
    }

    readonly property Component pictures: Component {
        Leaving {}
    }

    readonly property Connections watcher: Connections {
        target: motion.popup

        function onAboutToShow() {
            motion.arriving.stop();
            const left = motion.picture?.remaining ?? 0;
            const opacity = left * (motion.picture?.faceOpacity ?? 0);
            motion.discardPicture();
            if (!Tokens.motion) {
                motion.popup.opacity = 1;
                motion.arrived = 1;
                motion.dimmed = 1;
                return;
            }
            motion.face.transform = [motion.grown, motion.moved];
            motion.popup.opacity = opacity;
            motion.dimmed *= left;
            if (left === 0)
                motion.arrived = 0;
            motion.arriving.start();
        }

        function onAboutToHide() {
            motion.arriving.stop();
            const face = motion.face;
            // The popups' overlay holds it.
            if (!Tokens.motion || !face?.parent)
                return;
            motion.picture = motion.pictures.createObject(face.parent, {
                face: face,
                place: Qt.rect(face.x + motion.shiftNow.x, face.y + motion.shiftNow.y, face.width, face.height),
                faceOpacity: motion.popup.opacity,
                faceScale: motion.scaleNow,
                origin: motion.origin,
                scrim: motion.dims ? motion.scrimNow(Tokens.scrim) : "transparent"
            }) as Leaving;
        }
    }
}
