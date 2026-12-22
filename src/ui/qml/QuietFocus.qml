// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma Singleton

import QtQuick

// Focus given for a reason other than the keyboard. A control's
// visualFocus tells a keyboard focus from a click's, but an Item has no
// focus reason in QML, so an item that draws its own focus ring (the map)
// asks this instead: give() records the item it focuses for another reason,
// and the ring stays hidden while that item has the focus. A Tab into the
// item records nothing, so its ring shows.
QtObject {
    id: quiet

    // The item last focused for a reason other than the keyboard, until it
    // loses the focus (the item clears it: see the map in Main.qml).
    property Item item: null

    // Gives `target` the active focus for `reason`.
    function give(target: Item, reason: int) {
        if (!target)
            return;
        const keyboard = reason === Qt.TabFocusReason || reason === Qt.BacktabFocusReason || reason === Qt.ShortcutFocusReason;
        quiet.item = keyboard ? null : target;
        target.forceActiveFocus(reason);
        // A hidden or disabled item takes no focus, and would not clear it.
        if (!target.activeFocus && quiet.item === target)
            quiet.item = null;
    }
}
