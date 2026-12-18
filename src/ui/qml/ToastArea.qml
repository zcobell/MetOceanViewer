// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer.Design

// The toast area (docs/gui-design.md §4.6, §6.6): a NotificationListModel's
// rows as house Toasts, oldest at the top, each centered. The Shell puts it
// at the bottom center of the window.
//
// - Each row is one Toast, made when its row is inserted and destroyed when
//   its row is removed; a Repeater never remakes the others. A Toast
//   announces itself when it is made, so a toast on screen is never
//   announced again.
// - Each role binds to the Toast property of its name (`kind` as an int:
//   the Toast's Kind enum has app::Toast::Kind's order). Close and Escape
//   dismiss the row; an action acts on it. The model checks the index.
// - Focus: when the toast that holds the focus leaves (dismissed, acted on,
//   expired or withdrawn), the focus goes back to the item outside the area
//   that had it last, or, when that one is gone, hidden or there was none,
//   to `focusFallback` (the map). It goes back for the keyboard's reason when
//   the keyboard had brought it into the toast, so the focus ring shows
//   there too.
// - Width: no toast is squeezed. The window is never narrower than
//   Tokens.windowMinimumWidth, which holds the widest toast (a long title,
//   a full body, two actions and Details) with the shell's margins.
Column {
    id: area

    required property NotificationListModel notifications
    // Where the focus goes when the item that had it before is gone.
    property Item focusFallback: null

    // Whether `item` is the area or inside it.
    function holds(item: Item): bool {
        for (let it = item; it; it = it.parent) {
            if (it === area)
                return true;
        }
        return false;
    }

    spacing: Tokens.space2

    QtObject {
        id: focusReturn

        // The last item outside the area with the active focus. An Item
        // property, so it turns null when that item is destroyed.
        property Item item: null
        // Whether an item in the area has the focus, and whether it shows
        // the focus ring (the keyboard brought the focus there).
        property bool held: false
        property bool ring: false

        // Whether `scope` is `item` or one of its ancestors.
        function encloses(scope: Item, item: Item): bool {
            for (let it = item; it; it = it.parent) {
                if (it === scope)
                    return true;
            }
            return false;
        }

        // The active focus moved to `focused`. A leaving Toast that holds the
        // focus gives it up to an enclosing focus scope (the window's root
        // at the least): then the focus goes back.
        function moved(focused: Item) {
            if (focused && area.holds(focused)) {
                focusReturn.held = true;
                focusReturn.ring = (focused as T.Control)?.visualFocus ?? false;
                return;
            }
            const dropped = !focused || focusReturn.encloses(focused, area);
            if (dropped && focusReturn.held) {
                focusReturn.held = false;
                focusReturn.giveBack();
            } else if (!dropped) {
                focusReturn.held = false;
                focusReturn.item = focused;
            }
        }

        function giveBack() {
            // A hidden item (in a closed popup, a collapsed panel) cannot
            // take the focus.
            const target = focusReturn.item && focusReturn.item.visible ? focusReturn.item : area.focusFallback;
            target?.forceActiveFocus(focusReturn.ring ? Qt.TabFocusReason : Qt.OtherFocusReason);
        }
    }

    Connections {
        target: area.Window.window

        function onActiveFocusItemChanged() {
            focusReturn.moved(area.Window.activeFocusItem);
        }
    }

    Repeater {
        model: area.notifications

        Toast {
            id: toast

            required property int index
            required kind
            required title
            required body
            required details
            required actions

            // Centered. Not anchored: the Repeater unparents a leaving
            // Toast before it is destroyed.
            x: (area.width - toast.width) / 2

            onDismissRequested: area.notifications.dismiss(toast.index)
            onActionRequested: action => area.notifications.act(toast.index, action)
        }
    }
}
