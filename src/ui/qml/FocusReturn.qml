// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// Gives the focus back when it drops out of `area` (docs/gui-design.md
// §6.6, the shell's focus rule): an item in the area had the active focus,
// and that item went away (destroyed or hidden, with the area or alone),
// so Qt let the focus fall to an enclosing focus scope (the window's root
// at the least). It then goes to the item outside the area that had it
// last, when `backToPrevious` and that item is still there and visible,
// else to `fallback` (the map). It goes for the keyboard's reason when the
// keyboard had brought it into the area, so the focus ring shows again.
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

    // The last item outside the area with the active focus. An Item
    // property, so it turns null when that item is destroyed.
    property Item previous: null
    property bool focusInArea: false
    // The focus came into the area by the keyboard (its ring shows).
    property bool byKeyboard: false

    // The active focus moved to `focused`.
    function moved(focused: Item) {
        if (focused && ItemTree.encloses(keeper.area, focused)) {
            keeper.focusInArea = true;
            keeper.byKeyboard = (focused as T.Control)?.visualFocus ?? false;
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

    function giveBack() {
        // A hidden item (in a closed popup, a collapsed panel) cannot
        // take the focus.
        const back = keeper.backToPrevious && keeper.previous && keeper.previous.visible;
        const target = back ? keeper.previous : keeper.fallback;
        target?.forceActiveFocus(keeper.byKeyboard ? Qt.TabFocusReason : Qt.OtherFocusReason);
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

    readonly property Connections watcher: Connections {
        target: keeper.area.Window.window

        function onActiveFocusItemChanged() {
            keeper.moved(keeper.area.Window.activeFocusItem);
        }
    }
}
