// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// How a card over the map comes and goes (docs/gui-design.md §6.7): it fades in
// as it moves to its place from `away`, and fades out.
//
//     readonly property CardMotion motion: CardMotion { card: frame; away: Qt.point(24, 0) }
//
// It is drawn only, and follows the card's `visible`, which says at once that
// the card is there or gone; see PopupMotion. A card that is there from the
// start does not move.
QtObject {
    id: motion

    required property Item card
    // Where it comes from, relative to its place.
    required property point away
    // It goes back that way; else it fades where it is.
    property bool goesBack: false
    // What fades out instead of the card, for one whose content is emptied as
    // it hides: made in the card's last size.
    property Component standIn: null

    // 0 as it comes, 1 at its place.
    property real arrived: 1
    // What fades out now, null for nothing.
    property Leaving picture: null
    // Where the card last stood on screen: the change that hides it may give it
    // another size first.
    property rect lastPlace

    readonly property Translate shift: Translate {
        x: motion.away.x * (1 - motion.arrived)
        y: motion.away.y * (1 - motion.arrived)
    }

    readonly property ParallelAnimation arriving: ParallelAnimation {
        NumberAnimation {
            target: motion.card
            property: "opacity"
            to: 1
            duration: Tokens.durationShort
            easing.type: Tokens.easing
        }
        NumberAnimation {
            target: motion
            property: "arrived"
            to: 1
            duration: Tokens.durationMedium
            easing.type: Tokens.easing
        }
    }

    readonly property Component pictures: Component {
        Leaving {}
    }

    function notePlace() {
        const card = motion.card;
        if (card.visible)
            motion.lastPlace = Qt.rect(card.x, card.y, card.width, card.height);
    }

    function come() {
        motion.arriving.stop();
        motion.notePlace();
        const left = motion.picture?.remaining ?? 0;
        const opacity = left * (motion.picture?.faceOpacity ?? 0);
        motion.picture?.destroy();
        motion.picture = null;
        if (!Tokens.motion) {
            motion.card.opacity = 1;
            motion.arrived = 1;
            return;
        }
        motion.card.opacity = opacity;
        motion.arrived = motion.goesBack ? motion.arrived * left : left === 0 ? 0 : motion.arrived;
        motion.arriving.start();
    }

    function go() {
        motion.arriving.stop();
        const card = motion.card;
        if (!Tokens.motion || !card.parent)
            return;
        const place = motion.lastPlace;
        motion.picture = motion.pictures.createObject(card.parent, {
            face: motion.standIn ? null : card,
            place: Qt.rect(place.x + motion.shift.x, place.y + motion.shift.y, place.width, place.height),
            faceOpacity: card.opacity,
            drift: motion.goesBack ? Qt.point(motion.away.x * motion.arrived, motion.away.y * motion.arrived) : Qt.point(0, 0)
        }) as Leaving;
        if (motion.standIn)
            motion.picture.face = motion.standIn.createObject(motion.picture, {
                visible: false,
                width: place.width,
                height: place.height
            }) as Item;
    }

    readonly property Connections watcher: Connections {
        target: motion.card

        function onVisibleChanged() {
            if (motion.card.visible)
                motion.come();
            else
                motion.go();
        }
        // Later: not for a size the card gets as it hides.
        function onXChanged() {
            Qt.callLater(motion.notePlace);
        }
        function onYChanged() {
            Qt.callLater(motion.notePlace);
        }
        function onWidthChanged() {
            Qt.callLater(motion.notePlace);
        }
        function onHeightChanged() {
            Qt.callLater(motion.notePlace);
        }
    }

    Component.onCompleted: {
        motion.card.transform = [motion.shift];
        motion.notePlace();
    }
}
