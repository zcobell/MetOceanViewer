// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// The keyboard focus ring (docs/gui-design.md §6.4): a Tokens.focusRing
// outline just outside the item it fills. A control puts one in its
// background, or around its indicator, and binds `visible` to its
// visualFocus, so the ring shows on keyboard focus only:
//
//     FocusRing { visible: control.visualFocus; radius: parent.radius }
//
// Decoration: ignored by screen readers.
Item {
    id: ring

    // The corner radius of the shape the ring surrounds.
    property real radius: 0

    objectName: "focusRing" // what the controls' tests look for
    anchors.fill: parent

    Accessible.ignored: true

    Rectangle {
        anchors.fill: parent
        anchors.margins: -Tokens.focusRingWidth
        radius: ring.radius + Tokens.focusRingWidth
        color: "transparent"
        border.color: Tokens.focusRing
        border.width: Tokens.focusRingWidth
    }
}
