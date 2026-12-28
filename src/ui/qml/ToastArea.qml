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
// - Motion (docs/gui-design.md §6.7): a new Toast rises into its place, and
//   those above it move up from where they were; one that leaves fades and
//   sinks as a picture (Leaving), and those above it move down.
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

    // The toasts over row `row` were `by` higher or, negative, lower: they
    // move from there.
    function restack(row: int, by: real) {
        if (!Tokens.motion)
            return;
        Array.from({
            length: row
        }, (_, above) => toasts.itemAt(above) as MovingToast).forEach(toast => toast?.moveFrom(-by));
    }

    // What the user last saw of `toast`, whose item goes with its row.
    function leave(toast: MovingToast) {
        const parent = area.parent;
        if (!Tokens.motion || !parent)
            return;
        const at = toast.mapToItem(parent, 0, 0);
        const picture = pictures.createObject(parent, {
            place: Qt.rect(at.x, at.y, toast.width, toast.height),
            faceOpacity: toast.opacity,
            drift: Qt.point(0, Tokens.space2)
        }) as Leaving;
        picture.face = faces.createObject(picture, {
            visible: false,
            kind: toast.kind,
            title: toast.title,
            body: toast.body,
            details: toast.details,
            actions: toast.actions,
            progress: toast.progress,
            expanded: toast.expanded,
            maximumWidth: toast.maximumWidth
        }) as Toast;
    }

    Component {
        id: pictures

        Leaving {}
    }
    Component {
        id: faces

        Toast {
            silent: true
        }
    }

    component MovingToast: Toast {
        id: moving

        // How far under its place it is.
        property real lower: 0

        function moveFrom(by: real) {
            moving.lower += by;
            moveHome.restart();
        }

        transform: Translate {
            y: moving.lower
        }
        Component.onCompleted: {
            if (!Tokens.motion)
                return;
            moving.opacity = 0;
            fadeIn.start();
            moving.moveFrom(Tokens.space4);
        }

        NumberAnimation {
            id: moveHome

            target: moving
            property: "lower"
            to: 0
            duration: Tokens.durationMedium
            easing.type: Tokens.easing
        }
        NumberAnimation {
            id: fadeIn

            target: moving
            property: "opacity"
            to: 1
            duration: Tokens.durationShort
            easing.type: Tokens.easing
        }
    }

    FocusReturn {
        area: area
        fallback: area.focusFallback
        backToPrevious: true
    }

    Repeater {
        id: toasts

        model: area.notifications
        onItemAdded: (index, item) => area.restack(index, -(item.height + area.spacing))
        onItemRemoved: (index, item) => {
            area.restack(index, item.height + area.spacing);
            area.leave(item as MovingToast);
        }

        MovingToast {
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
