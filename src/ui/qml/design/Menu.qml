// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A popup menu of MenuRows (docs/gui-design.md §6.4), as wide as its
// widest row, drawn in the window in the house style on every platform
// (never a native menu).
//
//     IconButton {
//         glyph: Icons.menu
//         text: qsTr("Menu")
//         onClicked: appMenu.popup(this, 0, height)
//         Menu {
//             id: appMenu
//             MenuRow { glyph: Icons.settings; text: qsTr("Settings"); shortcutHint: "Ctrl ," }
//             MenuSeparator {}
//             MenuRow { text: qsTr("Quit"); shortcutHint: "Ctrl Q" }
//         }
//     }
//
// It takes the focus when it opens. Up and Down highlight the previous or
// next enabled row, Space and Enter trigger the highlighted one, which
// closes the menu; Escape closes it. Either way the focus goes back to
// where it was. A nested Menu is a submenu, its row made by `delegate`.
T.Menu {
    id: control

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.implicitContentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.implicitContentHeight + control.topPadding + control.bottomPadding)
    padding: Tokens.space2
    // Keeps it inside the window.
    margins: Tokens.space2
    // The style decides the default, which may be a native menu.
    popupType: T.Popup.Item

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

    background: PopupSurface {}
}
