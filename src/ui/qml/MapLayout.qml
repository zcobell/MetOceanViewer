// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// Who gets which part of the window beside the Details card
// (docs/chart-design.md §7.1): how tall the card may be, where the map's
// controls, the scale bar and the toasts stand, and the part of the map
// left free, where a flight puts a station. The Shell makes one and gives
// it the sizes; the Shell and Main.qml place their items by it. It holds
// numbers only, in the window's pixels, which are the map's too.
//
// The controls stand in the window's bottom right corner, under the card.
// When the card needs that room, they stand "aside": left of the card, the
// scale bar left of them.
//
// They move at most once while Details is open: `neededHeight` only grows
// until Details closes, and nothing it is made of depends on where the
// controls are. Only a resized window can move them again.
QtObject {
    id: layout

    // ---- what the Shell gives ----------------------------------------------

    required property real windowWidth
    required property real windowHeight
    // The bottom of the top row's cards.
    required property real topRowBottom
    // The right edge of the drawer: of the rail alone, and of the drawer as
    // it is, with the panel while that is open.
    required property real railRight
    required property real drawerRight
    // What the attribution keeps at the bottom of the window.
    required property real bottomInset
    // The Details card: whether it is open, its top left corner (known
    // while it is closed too) and the height its content asks for now.
    required property bool detailsOpen
    required property real detailsX
    required property real detailsY
    required property real detailsImplicitHeight

    // ---- the card and the controls -----------------------------------------

    // The tallest the card has asked to be since Details opened; 0 while it
    // is closed.
    property real neededHeight: 0
    // The card's height: what it asks for, short of the attribution. (The
    // controls below it need no word here: they stay below only a card that
    // leaves them their room.)
    readonly property real detailsHeight: Math.max(0, Math.min(layout.detailsImplicitHeight, layout.windowHeight - layout.detailsY - layout.bottomInset - Tokens.space2))

    readonly property bool controlsAside: layout.detailsOpen && layout.detailsY + layout.neededHeight > layout.windowHeight - Tokens.detailsBottomClearance
    // The room for them aside, between the drawer and the card.
    readonly property real asideRoom: layout.detailsX - layout.drawerRight
    // Where there is too little, the scale bar hides, then the controls:
    // the map's keys, wheel and pinch still work.
    readonly property bool scaleBarFits: !layout.controlsAside || layout.asideRoom >= Tokens.mapScaleWidth + Tokens.mapControlsWidth + 3 * Tokens.space3
    readonly property bool controlsFit: !layout.controlsAside || layout.asideRoom >= Tokens.mapControlsWidth + 2 * Tokens.space3
    // The left edge of the controls aside, there or not yet.
    readonly property real asideLeft: layout.detailsX - Tokens.space3 - Tokens.mapControlsWidth
    readonly property real controlsLeft: layout.controlsAside ? layout.asideLeft : layout.windowWidth - Tokens.space4 - Tokens.mapControlsWidth
    // The left edge of all that stands beside the open card: the card, or
    // the controls or the scale bar left of it.
    readonly property real cornerLeft: {
        if (!layout.controlsAside || !layout.controlsFit)
            return layout.detailsX;
        return layout.scaleBarFits ? layout.asideLeft - Tokens.space3 - Tokens.mapScaleWidth : layout.asideLeft;
    }

    // ---- the toasts --------------------------------------------------------

    // Whether they share the bottom of the window with the controls aside:
    // then they stand left of them, and the scale bar gives them its place.
    readonly property bool toastsAside: layout.controlsAside && layout.controlsFit
    // Where they start then: clear of the drawer, or over it when that
    // leaves too little.
    readonly property real toastsLeft: layout.asideLeft - layout.drawerRight - 2 * Tokens.space3 >= Tokens.toastRoomMinWidth ? layout.drawerRight + Tokens.space3 : Tokens.space4
    // The middle of a toast and the widest it may be: centered in the
    // window, clear of the corner on both sides, or in the room aside.
    readonly property real toastsCenter: layout.toastsAside ? (layout.toastsLeft + layout.asideLeft - Tokens.space3) / 2 : layout.windowWidth / 2
    readonly property real toastsMaximumWidth: layout.toastsAside ? layout.asideLeft - Tokens.space3 - layout.toastsLeft : layout.windowWidth - 2 * (Tokens.space4 + Tokens.mapControlsWidth + Tokens.space3 + Tokens.mapScaleWidth + Tokens.space2)

    // ---- the free map ------------------------------------------------------

    // The part of the map nothing covers while Details is open: right of
    // the drawer, left of the controls' place aside, below the top row and
    // above the attribution. That place counts before the controls are
    // there and while Details is closed, as the station a flight goes to
    // opens it. Where the open panel leaves too little, the panel does not
    // count: the station is then under the panel, not under the card.
    readonly property rect freeMap: {
        const left = layout.asideLeft - layout.drawerRight >= Tokens.freeMapMinWidth ? layout.drawerRight : layout.railRight;
        return Qt.rect(left, layout.topRowBottom, layout.asideLeft - left, layout.windowHeight - layout.bottomInset - layout.topRowBottom);
    }
    // The same, less the size of a station's mark at every edge: where a
    // station shows whole.
    readonly property rect markRoom: Qt.rect(layout.freeMap.x + Tokens.mapMarkRadius, layout.freeMap.y + Tokens.mapMarkRadius, layout.freeMap.width - 2 * Tokens.mapMarkRadius, layout.freeMap.height - 2 * Tokens.mapMarkRadius)

    // Whether the open card, as tall as it is now, or the controls' place
    // aside covers any of a station's mark at `at`.
    function covers(at: point): bool {
        if (!layout.detailsOpen)
            return false;
        const r = Tokens.mapMarkRadius;
        const underCard = at.x > layout.detailsX - r && at.y > layout.detailsY - r && at.y < layout.detailsY + layout.detailsHeight + r;
        const underControls = at.x > layout.asideLeft - r && at.x < layout.detailsX && at.y > layout.windowHeight - Tokens.detailsBottomClearance - r;
        return underCard || underControls;
    }

    function grow() {
        layout.neededHeight = layout.detailsOpen ? Math.max(layout.neededHeight, layout.detailsImplicitHeight) : 0;
    }

    onDetailsOpenChanged: layout.grow()
    onDetailsImplicitHeightChanged: layout.grow()
    Component.onCompleted: layout.grow()
}
