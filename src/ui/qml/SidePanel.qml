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
// tab with none); a line over it shows while the page goes on under it. A
// pane to screen readers, named by its tab. Its title and hide button are level
// with the rail's first tab, which stands at the panel's top. A page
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
    padding: Tokens.space4
    topPadding: Tokens.space2 + (Tokens.railTabHeight - Tokens.controlHeight) / 2
    background: null
    Accessible.name: panel.title

    // Set, not declared as a child: a child of this file would be a page.
    contentItem: ColumnLayout {
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: false
            spacing: Tokens.space2

            TextLabel {
                objectName: "panelTitle"
                Layout.fillWidth: true
                text: panel.title
                font.pixelSize: Tokens.titleSize
                font.weight: Tokens.weightSemiBold
                // The panel's name.
                Accessible.ignored: true
            }

            IconButton {
                objectName: "hidePanelButton"
                // Its icon ends near the content's edge, not its room.
                Layout.rightMargin: -Tokens.space2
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
            Layout.topMargin: Tokens.space4 - scroller.room
            // Its mark in the middle of the panel's margin.
            roomRight: Tokens.space3
            Layout.rightMargin: -scroller.roomRight
            Layout.bottomMargin: 0

            StackLayout {
                id: tabs

                currentIndex: panel.currentIndex
            }
        }

        // Across the panel, at the edge the page is cut at.
        Item {
            Layout.fillWidth: true
            Layout.leftMargin: -panel.leftPadding
            Layout.rightMargin: Tokens.outlineWidth - panel.rightPadding

            Rectangle {
                objectName: "footerLine"
                width: parent.width
                height: Tokens.outlineWidth
                visible: footerTabs.visible && !scroller.atYEnd
                color: Tokens.divider
            }
        }

        StackLayout {
            id: footerTabs

            objectName: "panelFooter"
            Layout.fillWidth: true
            // A layout in a layout grows by default: only the page does here.
            Layout.fillHeight: false
            Layout.topMargin: Tokens.space3
            currentIndex: panel.currentIndex
            visible: (footerTabs.children[footerTabs.currentIndex]?.implicitHeight ?? 0) > 0
        }
    }
}
