// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T

// An in-window modal (docs/gui-design.md §6.4, §1.3): its content on a
// solid raised surface, centered over a Tokens.scrim that takes every
// click and drop meant for the window beneath. While it is open, Tab and
// Shift Tab cycle through its own controls only. Escape closes it, and
// closing it, however it happens, gives the focus back to the item that
// had it when it opened, for the same reason (so the ring shows again
// after a keyboard open), or to `focusFallback` when that item is gone,
// hidden or disabled by then. A popup that opened over it keeps the focus. A
// dialog with a visible title, a Close button and footer buttons is a
// DialogFrame, which is a ModalHost.
//
// On open the focus is on the dialog itself; to focus a field instead,
// call its forceActiveFocus() in onOpened. A bare ModalHost closes by
// Escape only (closePolicy): its content supplies a pointer way to close
// it, a button that calls close().
//
// A Dialog to screen readers, named by its title, which a ModalHost does
// not draw. A Templates Dialog, not a bare Popup, because only a Dialog
// gives screen readers a name (a Popup takes no Accessible properties);
// it has no header or footer unless given one.
//
// It counts itself in OpenDialogs while it shows.
T.Dialog {
    id: host

    // Every modal is named for screen readers.
    required title

    implicitWidth: Math.max(host.implicitBackgroundWidth + host.leftInset + host.rightInset, host.implicitContentWidth + host.leftPadding + host.rightPadding, host.implicitHeaderWidth, host.implicitFooterWidth)
    implicitHeight: Math.max(host.implicitBackgroundHeight + host.topInset + host.bottomInset, host.implicitContentHeight + host.topPadding + host.bottomPadding + host.implicitHeaderHeight + host.implicitFooterHeight)
    anchors.centerIn: T.Overlay.overlay
    // Inside the window, never a window of its own, so it is drawn over
    // the map, under the same scrim, on every platform.
    popupType: T.Popup.Item
    modal: true
    focus: true
    // Not on a press outside: a stray click on the scrim must not throw
    // away what the dialog holds.
    closePolicy: T.Popup.CloseOnEscape
    margins: Tokens.space6
    padding: 0

    // Takes the focus when the item it came from cannot; null for none.
    property Item focusFallback: null
    // Where it grows from as it opens (PopupMotion).
    property int growsFrom: PopupMotion.Center

    readonly property PopupMotion motion: PopupMotion {
        popup: host
        from: host.growsFrom
        dims: true
    }

    // Where the focus goes back to: set as the host opens, cleared as it
    // closes. An Item property, so it turns null if the item is destroyed
    // meanwhile.
    QtObject {
        id: opener

        property Item item: null
        property int reason: Qt.OtherFocusReason
        // Another popup over this one had the focus as this one closed.
        property bool covered: false
    }

    // Its place in OpenDialogs.
    QtObject {
        id: entry

        property bool counted: false

        function count(shown: bool) {
            if (entry.counted === shown)
                return;
            entry.counted = shown;
            OpenDialogs.count += shown ? 1 : -1;
        }
    }

    // The focus is in another popup: a question that opened over this one.
    function isCovered(): bool {
        const overlay = T.Overlay.overlay;
        if (host.activeFocus || !overlay)
            return false;
        let item = overlay.Window.activeFocusItem;
        while (item && item !== overlay)
            item = item.parent;
        return item === overlay;
    }

    onVisibleChanged: entry.count(host.visible)
    // One made open says nothing of it, nor does one that goes while it is.
    Component.onCompleted: entry.count(host.visible)
    Component.onDestruction: entry.count(false)

    onAboutToHide: opener.covered = host.isCovered()
    onAboutToShow: {
        const anchor = host.parent;
        const focused = anchor ? anchor.Window.activeFocusItem : null;
        opener.item = focused;
        if (focused instanceof T.Control)
            opener.reason = (focused as T.Control).focusReason;
        else
            opener.reason = QuietFocus.isRinged(focused) ? Qt.TabFocusReason : Qt.OtherFocusReason;
    }
    onClosed: {
        const item = opener.item?.visible && opener.item.enabled ? opener.item : host.focusFallback;
        opener.item = null;
        if (!item || opener.covered)
            return;
        QuietFocus.give(item, opener.reason);
        // Qt may have given it the focus already, for another reason; the
        // reason decides whether its ring shows.
        if (item instanceof T.Control)
            (item as T.Control).focusReason = opener.reason;
    }

    T.Overlay.modal: Rectangle {
        objectName: "scrim" // what the tests look for
        color: host.motion.scrimNow(Tokens.scrim)

        // Qt keeps a press and the wheel from what the scrim covers.
        PinchStop {
            anchors.fill: parent
        }
    }

    background: RaisedSurface {
        elevation: Tokens.elevationMenu
        color: Tokens.surfaceSolid
    }
}
