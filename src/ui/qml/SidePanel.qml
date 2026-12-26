// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import MetOceanViewer.Design

// The drawer's panel beside the rail (docs/gui-design.md §6.6, decision
// 104), drawn on the drawer's card (Shell.qml), so it has no surface of its
// own: a frame with
// the current tab's title, a button that hides the panel, and the pages,
// the items declared inside it (a default content slot), one per rail tab
// in the rail's order; the page at `currentIndex` shows. Under the pages,
// pinned outside the scroller, the current tab's footer, if any: the
// items of `footers`, one per tab in the same order (an empty Item for a
// tab with none). A pane to screen readers, named by its tab. A page
// taller than the panel scrolls, with a scroll indicator, and follows the
// keyboard's focus.
T.Pane {
    id: panel

    // The rail's current tab: the page that shows.
    required property int currentIndex
    // The current tab's name.
    required property string title
    // The pages, one per rail tab.
    default property alias pages: tabs.data
    // The footers, one per rail tab, pinned under its page.
    property alias footers: footerTabs.data

    // The hide button was pressed.
    signal hideRequested

    implicitWidth: Tokens.sidePanelWidth
    implicitHeight: panel.implicitContentHeight + panel.topPadding + panel.bottomPadding
    padding: Tokens.space2
    background: null
    Accessible.name: panel.title

    // Set, not declared as a child: a child of this file would be a page.
    contentItem: ColumnLayout {
        spacing: Tokens.space3

        RowLayout {
            Layout.fillWidth: true
            spacing: Tokens.space2

            TextLabel {
                Layout.fillWidth: true
                text: panel.title
                font.pixelSize: Tokens.titleSize
                font.weight: Tokens.weightSemiBold
                // The panel's name.
                Accessible.ignored: true
            }

            IconButton {
                objectName: "hidePanelButton"
                glyph: Icons.left_panel_close
                text: qsTr("Hide panel")
                onClicked: panel.hideRequested()
            }
        }

        FocusScroller {
            id: scroller

            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: -scroller.room

            StackLayout {
                id: tabs

                currentIndex: panel.currentIndex
            }
        }

        StackLayout {
            id: footerTabs

            objectName: "panelFooter"
            Layout.fillWidth: true
            currentIndex: panel.currentIndex
            visible: (footerTabs.children[footerTabs.currentIndex]?.implicitHeight ?? 0) > 0
        }
    }
}
