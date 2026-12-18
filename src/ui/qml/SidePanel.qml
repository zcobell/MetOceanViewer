// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The left panel beside the rail (docs/gui-design.md §6.6): the current
// tab's title, a button that hides the panel, and the tab's content, the
// Data tab (DataPanel) or the Query tab (QueryPanel). A pane to screen
// readers, named by its tab. Content taller than the panel scrolls, and
// follows the keyboard's focus.
Card {
    id: panel

    // The rail's current tab: 0 Data, 1 Query.
    required property int currentIndex
    // The current tab's name.
    required property string title
    required property StationLayers stationLayers
    required property Command addData

    // The hide button was pressed.
    signal hideRequested

    implicitWidth: Tokens.sidePanelWidth
    padding: Tokens.space4
    Accessible.name: panel.title

    ColumnLayout {
        anchors.fill: parent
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

                DataPanel {
                    stationLayers: panel.stationLayers
                    addData: panel.addData
                }

                QueryPanel {}
            }

            Connections {
                target: panel.Window.window

                function onActiveFocusItemChanged() {
                    const focused = panel.Window.activeFocusItem;
                    for (let it = focused; it; it = it.parent) {
                        if (it === tabs) {
                            scroller.reveal(focused);
                            return;
                        }
                    }
                }
            }
        }
    }
}
