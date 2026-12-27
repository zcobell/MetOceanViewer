// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A popup that a control opens beside itself (docs/gui-design.md §6.4): the
// raised surface of a Menu around any content, kept inside the window. Its
// parent is the control that opens it, to which it gives the focus back.
// MenuField's list and the Details bar's Range popover are ones.
//
//     FieldButton {
//         id: field
//         onOpenRequested: popover.toggle()
//         Popover { id: popover; y: field.height + Tokens.space1; contentItem: ... }
//     }
//
// Escape and a press outside it and its parent close it; the parent's own click
// does through toggle(). Closing gives the focus to the parent, for the
// keyboard's reason when the keyboard opened it, so the ring shows. dismiss()
// is for what closes it from elsewhere (the thing it edits is gone): it gives
// the focus back only if the popup has it, so it never takes it from where the
// user went.
T.Popup {
    id: control

    // The keyboard opened it.
    property bool byKeyboard: false
    // Closing gives the focus back to the parent.
    property bool returnsFocus: true
    // Open, it counts in OpenPopups.
    readonly property PopupCount openCount: PopupCount {
        shown: control.visible
    }

    // For the control that opens it: a click opens it, the next one closes it.
    function toggle() {
        if (control.visible)
            control.close();
        else
            control.open();
    }

    function dismiss() {
        control.returnsFocus = control.activeFocus;
        control.close();
    }

    implicitWidth: control.implicitContentWidth + control.leftPadding + control.rightPadding
    implicitHeight: control.implicitContentHeight + control.topPadding + control.bottomPadding
    padding: Tokens.space2
    // Keeps it inside the window.
    margins: Tokens.space2
    // The style decides the default, which may be a native window.
    popupType: T.Popup.Item
    focus: true
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent

    onAboutToShow: {
        control.byKeyboard = (control.parent as T.Control)?.visualFocus ?? false;
        control.returnsFocus = true;
    }
    onClosed: {
        const opener = control.parent as T.Control;
        if (!control.returnsFocus || !opener || !opener.visible || !opener.enabled)
            return;
        // The popup may have given the focus back already, for its own
        // reason.
        const reason = control.byKeyboard ? Qt.TabFocusReason : Qt.PopupFocusReason;
        if (opener.activeFocus && opener.focusReason !== reason)
            opener.focus = false;
        opener.forceActiveFocus(reason);
    }

    background: RaisedSurface {
        elevation: Tokens.elevationMenu
        color: Tokens.surfaceSolid
    }

    readonly property PopupMotion motion: PopupMotion {
        popup: control
    }
}
