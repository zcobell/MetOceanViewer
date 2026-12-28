// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// The picture of an item that has just gone, fading out where the item stood
// (docs/gui-design.md §6.7). The item itself is gone at once: its focus, its
// clicks and its place in the accessibility tree never wait for this picture,
// which takes no event. One exists only while something leaves: PopupMotion,
// CardMotion and the toast area make it, and it destroys itself.
Item {
    id: leaving

    // What went; it may be hidden or out of the scene by now. Its picture is
    // taken once, in the next frame, without its own opacity and transform.
    property Item face: null
    // Where it stood in the parent of this item, and how far drawn it was.
    required property rect place
    property real faceOpacity: 1
    property real faceScale: 1
    // What it was drawn about, in the item.
    property point origin: Qt.point(0, 0)
    // How far it goes on its way out.
    property point drift: Qt.point(0, 0)
    // What dimmed the window under it, as far as it did.
    property color scrim: "transparent"

    // 1 as it starts, 0 gone.
    property real remaining: 1

    objectName: "leaving"
    anchors.fill: parent

    Rectangle {
        anchors.fill: parent
        opacity: leaving.remaining
        color: leaving.scrim
    }

    ShaderEffectSource {
        // The shadow reaches past the item.
        readonly property real reach: Tokens.shadowReach

        x: leaving.place.x - reach + leaving.drift.x * (1 - leaving.remaining)
        y: leaving.place.y - reach + leaving.drift.y * (1 - leaving.remaining)
        width: leaving.place.width + 2 * reach
        height: leaving.place.height + 2 * reach
        opacity: leaving.faceOpacity * leaving.remaining
        sourceItem: leaving.face
        sourceRect: Qt.rect(-reach, -reach, width, height)
        // One picture, not one per frame.
        live: false
        transform: Scale {
            origin.x: leaving.origin.x + Tokens.shadowReach
            origin.y: leaving.origin.y + Tokens.shadowReach
            xScale: leaving.faceScale
            yScale: leaving.faceScale
        }
    }

    NumberAnimation {
        target: leaving
        property: "remaining"
        running: true
        to: 0
        duration: Tokens.durationShort
        easing.type: Tokens.easing
        onFinished: leaving.destroy()
    }
}
