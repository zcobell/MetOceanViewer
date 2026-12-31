// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// Who gets which part of the window: where the map's controls stand and what
// ends above them, how tall the Details card may be, where the toasts stand, and
// the part of the map that Details leaves free, where a flight puts a station.
// The Shell makes one and gives it the sizes; the Shell and Main.qml place their
// items by it, and StationMap.qml brings stations into its free map. It holds
// numbers only, in the window's pixels, which are the map's too.
//
// The controls have the window's bottom left corner to themselves, whatever is
// open: their place depends on the window's height alone.
QtObject {
    id: layout

    // ---- what the Shell gives ----------------------------------------------

    required property real windowWidth
    required property real windowHeight
    // The bottom of the top row's cards.
    required property real topRowBottom
    // The right edge of the drawer: of the closed one, and of the drawer as it
    // is, open or closed.
    required property real closedDrawerRight
    required property real drawerRight
    // What the attribution keeps at the bottom of the window (Main.qml
    // measures it). The scale bar beside it is taller; Details, which ends
    // space2 above this, clears it by 4 px.
    required property real bottomInset
    // The Details card: whether it is open, its top left corner (known
    // while it is closed too) and the height its content asks for now.
    required property bool detailsOpen
    required property real detailsX
    required property real detailsY
    required property real detailsImplicitHeight

    // ---- the controls and the card -----------------------------------------

    // The top of the map's controls.
    readonly property real controlsTop: layout.windowHeight - Tokens.space4 - Tokens.mapControlsHeight
    // Where the open drawer and the toasts end, above them.
    readonly property real aboveControls: layout.controlsTop - Tokens.space2

    // The card's height: what it asks for, short of the attribution. This is
    // where it ends up; while it grows it has less, and nothing else moves with
    // it (heightOf, the Shell's).
    readonly property real detailsHeight: layout.heightOf(layout.detailsImplicitHeight)
    // The height of a card that asks for `asked`.
    function heightOf(asked: real): real {
        return Math.max(0, Math.min(asked, layout.windowHeight - layout.detailsY - layout.bottomInset - Tokens.space2));
    }

    // ---- the toasts --------------------------------------------------------

    // The room they are centered in. It is the free map right of the open
    // drawer, up to Details or the window's edge, so that no toast lies over
    // "Add data…" while there is room beside it. Where that is too little, it is
    // over the drawer, up to Details. In the least window the style menu then
    // covers part of a toast while it is open: beside both there is no room for
    // one. Otherwise, with Details closed, it is the window's middle, clear of
    // the style menu at the left and of as much at the right.
    readonly property real toastsEnd: layout.detailsOpen ? layout.detailsX - Tokens.space2 : layout.windowWidth - Tokens.space4
    readonly property bool toastsBesideDrawer: layout.drawerRight > layout.closedDrawerRight && layout.toastsEnd - layout.drawerRight - Tokens.space2 >= Tokens.toastRoomMinWidth
    readonly property real toastsLeft: {
        if (layout.toastsBesideDrawer)
            return layout.drawerRight + Tokens.space2;
        return layout.detailsOpen ? layout.closedDrawerRight + Tokens.space2 : Tokens.toastSideRoom;
    }
    readonly property real toastsRight: layout.detailsOpen || layout.toastsBesideDrawer ? layout.toastsEnd : layout.windowWidth - Tokens.toastSideRoom
    readonly property real toastsCenter: (layout.toastsLeft + layout.toastsRight) / 2
    readonly property real toastsMaximumWidth: Math.max(Tokens.toastRoomMinWidth, layout.toastsRight - layout.toastsLeft)

    // ---- the free map ------------------------------------------------------

    // The part of the map that Details leaves free: right of the drawer, left of
    // Details, below the top row and above the attribution. It is the same while
    // Details is closed, as the station a flight goes to opens it. Where the open
    // drawer leaves too little, it does not count: the station is then under the
    // drawer, not under the card.
    //
    // The map's controls and the toasts stand in it. Only Details matters: it
    // opens over a station because the station was picked. And a flight ends in
    // the middle and a pan at Details' edge, neither in the controls' corner.
    readonly property rect freeMap: {
        const left = layout.detailsX - layout.drawerRight >= Tokens.freeMapMinWidth ? layout.drawerRight : layout.closedDrawerRight;
        return Qt.rect(left, layout.topRowBottom, layout.detailsX - left, layout.windowHeight - layout.bottomInset - layout.topRowBottom);
    }
    // The same, less the size of a station's mark at every edge: where a
    // station shows whole. covers() is false everywhere in it, however tall
    // the card, so a station brought here needs no second pan.
    readonly property rect markRoom: Qt.rect(layout.freeMap.x + Tokens.mapMarkRadius, layout.freeMap.y + Tokens.mapMarkRadius, layout.freeMap.width - 2 * Tokens.mapMarkRadius, layout.freeMap.height - 2 * Tokens.mapMarkRadius)

    // Whether the open card, as tall as it is now, covers any of a station's
    // mark at `at`.
    function covers(at: point): bool {
        const r = Tokens.mapMarkRadius;
        return layout.detailsOpen && at.x > layout.detailsX - r && at.y > layout.detailsY - r && at.y < layout.detailsY + layout.detailsHeight + r;
    }
}
