// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A popup menu of MenuRows (docs/gui-design.md §6.4), as wide as its
// widest row, drawn in the window in the house style on every platform
// (never a native menu). Put it in the control that opens it, Tokens.space1
// below that control, and toggle() it:
//
//     IconButton {
//         glyph: Icons.menu
//         text: qsTr("Menu")
//         onClicked: appMenu.toggle()
//         Menu {
//             id: appMenu
//             y: parent.height + Tokens.space1
//             MenuRow { glyph: Icons.settings; text: qsTr("Settings"); shortcutHint: "Ctrl ," }
//             MenuSeparator {}
//             MenuRow { text: qsTr("Quit"); shortcutHint: "Ctrl Q" }
//         }
//     }
//
// It takes the focus when it opens. Up and Down highlight the previous or next
// enabled row, Space and Enter trigger the highlighted one, which closes the
// menu; Escape and a press outside it and its button close it. Either way the
// focus goes back to where it was. A nested Menu is a submenu, its row made by
// `delegate` and marked with a chevron; it opens beside its row (cascading) on
// Right, Space, Enter or a click, and Left or Escape closes it (Right and Left
// swap in a right-to-left layout).
T.Menu {
    id: control

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.implicitContentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.implicitContentHeight + control.topPadding + control.bottomPadding)
    padding: Tokens.space2
    // Keeps it inside the window.
    margins: Tokens.space2
    // The style decides the default, which may be a native menu.
    popupType: T.Popup.Item
    // Not a press on the button that opens it: its click would open the menu
    // again. That click calls toggle().
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent
    // A submenu opens beside its row, its parent open; Qt's default
    // depends on the platform.
    cascade: true
    // Its distance from that menu, as a menu's from its button.
    overlap: -Tokens.space1

    // Of a submenu, for the row that opens it (MenuRow's glyph, detail and
    // hint).
    property string glyph: ""
    property string detail: ""
    property string hint: ""
    // Set by the row of a submenu when a key opens the submenu: Qt gives
    // the submenu's first row the same focus reason from a key as from a
    // click, and only the keyboard's shows the ring.
    property bool openedFromKeyboard: false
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

    onClosed: control.openedFromKeyboard = false

    delegate: MenuRow {}

    contentItem: ListView {
        // The widest row.
        implicitWidth: {
            let widest = 0;
            for (let i = 0; i < control.count; ++i)
                widest = Math.max(widest, control.itemAt(i).implicitWidth);
            return widest;
        }
        implicitHeight: contentHeight
        model: control.contentModel
        // Scrolls only when the rows do not fit.
        interactive: Window.window ? contentHeight + control.topPadding + control.bottomPadding > control.height : false
        // The menu moves the highlight: the list, which would take the
        // arrows once it scrolls, must not.
        keyNavigationEnabled: false
        clip: true
        currentIndex: control.currentIndex
    }

    background: RaisedSurface {
        elevation: Tokens.elevationMenu
        color: Tokens.surfaceSolid
    }

    readonly property PopupMotion motion: PopupMotion {
        popup: control
    }
}
