// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer.Design

// The toast area (docs/gui-design.md §4.6, §6.6): a NotificationListModel's
// rows as house Toasts, oldest at the top, each centered. The Shell puts it
// at the bottom of the window (MapLayout).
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
//   that had it last, or, when that one is destroyed, hidden or there was
//   none, to `focusFallback` (the map); see FocusReturn.
// - Width: each Toast is capped at `maximumToastWidth` (decision 100; the
//   Shell keeps it clear of the map's corner), its body wrapping.
Column {
    id: area

    required property NotificationListModel notifications
    // Where the focus goes when the item that had it before is gone.
    property Item focusFallback: null
    // The widest a toast may be.
    property real maximumToastWidth: Number.POSITIVE_INFINITY
    // The toasts on screen.
    readonly property int count: toasts.count

    spacing: Tokens.space2

    FocusReturn {
        area: area
        fallback: area.focusFallback
        backToPrevious: true
    }

    Repeater {
        id: toasts

        model: area.notifications

        Toast {
            id: toast

            required property int index
            required kind
            required title
            required body
            required details
            required actions
            required progress

            // Centered. Not anchored: the Repeater unparents a leaving
            // Toast before it is destroyed.
            x: (area.width - toast.width) / 2
            maximumWidth: area.maximumToastWidth

            onDismissRequested: area.notifications.dismiss(toast.index)
            onActionRequested: action => area.notifications.act(toast.index, action)
        }
    }
}
