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
// in the rail's order; the page at `currentIndex` shows. A pane to screen
// readers, named by its tab. A page taller than the panel scrolls, and
// follows the keyboard's focus.
T.Pane {
    id: panel

    // The rail's current tab: the page that shows.
    required property int currentIndex
    // The current tab's name.
    required property string title
    // The pages, one per rail tab.
    default property alias pages: tabs.data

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

        Flickable {
            id: scroller

            // Scrolls `item`, inside the content, into view.
            function reveal(item: Item) {
                const top = item.mapToItem(scroller.contentItem, 0, 0).y;
                if (top < scroller.contentY)
                    scroller.contentY = top;
                else if (top + item.height > scroller.contentY + scroller.height)
                    scroller.contentY = top + item.height - scroller.height;
            }

            Layout.fillWidth: true
            Layout.fillHeight: true
            implicitHeight: tabs.implicitHeight
            contentWidth: width
            contentHeight: tabs.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: scroller.contentHeight > scroller.height

            StackLayout {
                id: tabs

                width: scroller.width
                currentIndex: panel.currentIndex
            }

            Connections {
                target: panel.Window.window

                function onActiveFocusItemChanged() {
                    const focused = panel.Window.activeFocusItem;
                    if (focused && ItemTree.encloses(tabs, focused))
                        scroller.reveal(focused);
                }
            }
        }
    }
}
