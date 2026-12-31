// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// Gives the focus back when it drops out of `area` (docs/gui-design.md
// §6.6, the shell's focus rule): an item in the area had the active focus,
// and that item went away (destroyed or hidden, with the area or alone),
// so Qt let the focus fall to an enclosing focus scope (the window's root
// at the least). It then goes to the item outside the area that had it
// last, when `backToPrevious` and that item is still there and visible,
// else to `fallback` (the map). It goes for the keyboard's reason when the
// keyboard had brought it into the area, so the focus ring shows again.
//
// The focus may also drop to a place inside the area where no ring shows it:
// to a scope around the item that went, or it stays on that item, hidden. With
// `inside` it goes on to that item, for the same reason as above, once
// everything that changed with it has settled.
//
// A move the user makes, out of the area to another item, is left alone.
QtObject {
    id: keeper

    // The item whose focus this gives back.
    required property Item area
    // Where the focus goes when there is no item to go back to.
    property Item fallback: null
    // Whether the focus goes back to the item that had it before the area.
    property bool backToPrevious: false
    // What has the focus in the area when the item that had it is gone and the
    // area is not: always one that is visible. null leaves it where it is.
    property Item inside: null

    // The last item outside the area with the active focus. An Item
    // property, so it turns null when that item is destroyed.
    property Item previous: null
    property bool focusInArea: false
    // The last item in the area with the active focus.
    property Item holder: null
    // The focus came into the area by the keyboard (its ring shows).
    property bool byKeyboard: false

    // The active focus moved to `focused`.
    function moved(focused: Item) {
        // Another application is in front: nothing has the active focus, but
        // none was lost. It comes back with the window.
        if (!focused && !keeper.area.Window.active)
            return;
        if (focused && ItemTree.encloses(keeper.area, focused)) {
            keeper.focusInArea = true;
            keeper.holder = focused;
            // Not a scope that it dropped to, which has no ring to ask about.
            if (focused.activeFocusOnTab)
                keeper.byKeyboard = QuietFocus.isRinged(focused);
            Qt.callLater(keeper.goInside);
            return;
        }
        const dropped = !focused || ItemTree.encloses(focused, keeper.area);
        if (dropped && keeper.focusInArea) {
            keeper.focusInArea = false;
            keeper.giveBack();
        } else if (!dropped) {
            keeper.focusInArea = false;
            keeper.previous = focused;
        }
    }

    // The focus is still in the area, but on a hidden item or on what is around
    // `inside`: there it goes.
    function goInside() {
        const focused = keeper.area.Window.activeFocusItem;
        if (!keeper.inside || !focused || !keeper.area.visible || !ItemTree.encloses(keeper.area, focused))
            return;
        if (focused.visible && (focused === keeper.inside || !ItemTree.encloses(focused, keeper.inside)))
            return;
        QuietFocus.give(keeper.inside, keeper.byKeyboard ? Qt.TabFocusReason : Qt.OtherFocusReason);
    }

    function giveBack() {
        // A hidden item (in a closed popup, a collapsed panel) cannot
        // take the focus.
        const back = keeper.backToPrevious && keeper.previous && keeper.previous.visible;
        const target = back ? keeper.previous : keeper.fallback;
        QuietFocus.give(target, keeper.byKeyboard ? Qt.TabFocusReason : Qt.OtherFocusReason);
    }

    // Hiding the area may leave the focus on a hidden item inside it: then
    // it goes back as well.
    readonly property Connections hider: Connections {
        target: keeper.area

        function onVisibleChanged() {
            if (!keeper.area.visible && keeper.focusInArea) {
                keeper.focusInArea = false;
                keeper.giveBack();
            }
        }
    }

    readonly property Connections holderHider: Connections {
        target: keeper.inside ? keeper.holder : null

        function onVisibleChanged() {
            Qt.callLater(keeper.goInside);
        }
    }

    readonly property Connections watcher: Connections {
        target: keeper.area.Window.window

        function onActiveFocusItemChanged() {
            keeper.moved(keeper.area.Window.activeFocusItem);
        }
    }
}
