// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// Who gets which part of the window beside the Details card
// (docs/chart-design.md §7.1): how tall the card may be, where the map's
// controls, the scale bar and the toasts stand, and the part of the map
// left free, where a flight puts a station. The Shell makes one and gives
// it the sizes; the Shell and Main.qml place their items by it, and
// StationMap.qml brings stations into its free map. It holds numbers only,
// in the window's pixels, which are the map's too.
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
    // What the attribution keeps at the bottom of the window (Main.qml
    // measures it).
    required property real bottomInset
    // The Details card: whether it is open, its top left corner (known
    // while it is closed too) and the height its content asks for now.
    // A Layout's height follows its content a frame later: the closed
    // card has long been back to its short, empty height when it opens.
    required property bool detailsOpen
    required property real detailsX
    required property real detailsY
    required property real detailsImplicitHeight
    // Whether a toast shows.
    required property bool toastShown

    // ---- the card and the controls -----------------------------------------

    // The tallest the card has asked to be since Details opened; 0 while it
    // is closed. Only trackNeededHeight writes it.
    property real neededHeight: 0
    // The card's height: what it asks for, short of the attribution. The
    // controls do not limit it: they stay below only a card that ends above
    // them. This is where it ends up; while it grows it has less, and nothing
    // else moves with it (heightOf, the Shell's).
    readonly property real detailsHeight: layout.heightOf(layout.detailsImplicitHeight)
    // The height of a card that asks for `asked`.
    function heightOf(asked: real): real {
        return Math.max(0, Math.min(asked, layout.windowHeight - layout.detailsY - layout.bottomInset - Tokens.space2));
    }

    // The top of the controls' part of the window, in the corner or aside.
    readonly property real controlsTop: layout.windowHeight - Tokens.detailsBottomClearance
    readonly property bool controlsAside: layout.detailsOpen && layout.detailsY + layout.neededHeight > layout.controlsTop
    // The left edges of the controls and of the scale bar aside, there or
    // not yet.
    readonly property real asideLeft: layout.detailsX - Tokens.space3 - Tokens.mapControlsWidth
    readonly property real scaleBarAsideLeft: layout.asideLeft - Tokens.space3 - Tokens.mapScaleWidth
    readonly property real controlsLeft: layout.controlsAside ? layout.asideLeft : layout.windowWidth - Tokens.space4 - Tokens.mapControlsWidth
    // Where the drawer leaves too little room beside the card, the scale
    // bar hides, then the controls: the map's keys, wheel and pinch still
    // work.
    readonly property bool scaleBarFits: !layout.controlsAside || layout.scaleBarAsideLeft - Tokens.space3 >= layout.drawerRight
    readonly property bool controlsFit: !layout.controlsAside || layout.asideLeft - Tokens.space3 >= layout.drawerRight
    // Aside, the scale bar gives its place to a toast.
    readonly property bool scaleBarHasPlace: layout.scaleBarFits && !(layout.toastsAside && layout.toastShown)
    // The left edge of all that stands beside the open card: the card, or
    // the controls or the scale bar's place left of it.
    readonly property real detailsGroupLeft: {
        if (!layout.controlsAside || !layout.controlsFit)
            return layout.detailsX;
        return layout.scaleBarFits ? layout.scaleBarAsideLeft : layout.asideLeft;
    }

    // ---- the toasts --------------------------------------------------------

    // Whether they share the bottom of the window with the controls aside:
    // then they stand left of them.
    readonly property bool toastsAside: layout.controlsAside && layout.controlsFit
    // The room they are centered in. With toastsAside it is the room left of
    // the controls, clear of the drawer, or over the drawer when that leaves
    // too little. Otherwise it is the window's middle, clear of the controls
    // and the scale bar in the corner and of as much on the other side.
    readonly property real toastsRight: layout.toastsAside ? layout.asideLeft - Tokens.space3 : layout.controlsLeft - Tokens.space3 - Tokens.mapScaleWidth - Tokens.space2
    readonly property real toastsLeft: {
        if (!layout.toastsAside)
            return layout.windowWidth - layout.toastsRight;
        const clearOfDrawer = layout.drawerRight + Tokens.space3;
        return layout.toastsRight - clearOfDrawer >= Tokens.toastRoomMinWidth ? clearOfDrawer : Tokens.space4;
    }
    readonly property real toastsCenter: (layout.toastsLeft + layout.toastsRight) / 2
    readonly property real toastsMaximumWidth: layout.toastsRight - layout.toastsLeft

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
    // station shows whole. covers() is false everywhere in it, however tall
    // the card, so a station brought here needs no second pan.
    readonly property rect markRoom: Qt.rect(layout.freeMap.x + Tokens.mapMarkRadius, layout.freeMap.y + Tokens.mapMarkRadius, layout.freeMap.width - 2 * Tokens.mapMarkRadius, layout.freeMap.height - 2 * Tokens.mapMarkRadius)

    // Whether the open card, as tall as it is now, or the controls' place
    // aside covers any of a station's mark at `at`.
    function covers(at: point): bool {
        if (!layout.detailsOpen)
            return false;
        const r = Tokens.mapMarkRadius;
        const underCard = at.x > layout.detailsX - r && at.y > layout.detailsY - r && at.y < layout.detailsY + layout.detailsHeight + r;
        const underControls = at.x > layout.asideLeft - r && at.x < layout.detailsX && at.y > layout.controlsTop - r;
        return underCard || underControls;
    }

    // The height since Details opened starts anew each time it opens.
    function trackNeededHeight() {
        layout.neededHeight = layout.detailsOpen ? Math.max(layout.neededHeight, layout.detailsImplicitHeight) : 0;
    }

    onDetailsOpenChanged: layout.trackNeededHeight()
    onDetailsImplicitHeightChanged: layout.trackNeededHeight()
    Component.onCompleted: layout.trackNeededHeight()
}
