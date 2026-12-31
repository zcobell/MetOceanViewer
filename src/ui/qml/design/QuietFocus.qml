// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma Singleton

import QtQuick
import QtQuick.Templates as T

// Focus given for a reason other than the keyboard. A control's
// visualFocus tells a keyboard focus from a click's, but an Item has no
// focus reason in QML, so an item that draws its own focus ring
// asks this instead (the application's map and its chart): give() records the
// item it focuses for another reason, and the ring stays hidden while that item
// has the focus. A Tab into the item records nothing, so its ring shows.
//
// isRinged() is the one answer to whether an item shows its ring, of either
// kind: for the ring itself, and for whoever gives the focus back as it was.
QtObject {
    id: quiet

    // The item last focused for a reason other than the keyboard, until the
    // focus goes to another item of its window.
    property Item item: null

    readonly property Connections watcher: Connections {
        target: quiet.item

        // While another application is in front, no item of the window has the
        // active focus: it comes back to this one, which stays quiet. The
        // item's own `focus` would not tell that from a move: in a Loader, a
        // focus scope, it stays true when the focus goes elsewhere.
        function onActiveFocusChanged() {
            if (quiet.item && !quiet.item.activeFocus && quiet.item.Window.activeFocusItem)
                quiet.item = null;
        }
    }

    // Whether `item` has the active focus and shows it, the keyboard having
    // brought it there.
    function isRinged(item: Item): bool {
        if (!item || !item.activeFocus)
            return false;
        return item instanceof T.Control ? (item as T.Control).visualFocus : quiet.item !== item;
    }

    // Gives `target` the active focus for `reason`.
    function give(target: Item, reason: int) {
        if (!target)
            return;
        const keyboard = reason === Qt.TabFocusReason || reason === Qt.BacktabFocusReason || reason === Qt.ShortcutFocusReason;
        quiet.item = keyboard ? null : target;
        target.forceActiveFocus(reason);
        // Qt may have given it the focus already, for another reason, as the item
        // that had it went or was disabled; the reason decides whether a control
        // shows its ring.
        if (target instanceof T.Control && target.activeFocus)
            (target as T.Control).focusReason = reason;
        // A disabled item takes no focus, and so never loses it. In a window that
        // is not active, the item gets it when the user comes back.
        if (target.Window.activeFocusItem && !target.activeFocus && quiet.item === target)
            quiet.item = null;
    }
}
