// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import MetOceanViewer.Design

// The drawer's panel, drawn on the drawer's card (Shell.qml), so it has no
// surface of its own: at its top the room for the DataButton, which is its
// header, and beside it a button that hides the panel; under them the page, the
// item declared inside it (a default content slot), which scrolls where it is
// taller than the panel, with a scroll indicator, and follows the keyboard's
// focus; and pinned at the foot, outside the scroller, the `footer`. A line
// over that shows while the page goes on under it. A pane to screen readers,
// named by its `title`.
T.Pane {
    id: panel

    // What the DataButton shows, the panel's name.
    required property string title
    default property alias page: scroller.content
    property alias footer: footerSlot.data

    // The hide button was pressed.
    signal hideRequested

    implicitWidth: Tokens.sidePanelWidth
    implicitHeight: panel.implicitContentHeight + panel.topPadding + panel.bottomPadding
    padding: Tokens.space4
    // Its header is level with the closed drawer's button. The Shell puts that
    // button, open, at this height too.
    topPadding: Tokens.space2 + (Tokens.dataButtonHeight - Tokens.controlHeight) / 2
    background: null
    Accessible.name: panel.title

    // Set, not declared as a child: a child of this file would be the page.
    contentItem: ColumnLayout {
        spacing: 0

        IconButton {
            objectName: "hidePanelButton"
            Layout.alignment: Qt.AlignRight
            // Its icon ends near the content's edge, not its room.
            Layout.rightMargin: -Tokens.space2
            glyph: Icons.left_panel_close
            text: qsTr("Hide panel")
            onClicked: panel.hideRequested()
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
                visible: !scroller.atYEnd
                color: Tokens.divider
            }
        }

        ColumnLayout {
            id: footerSlot

            Layout.fillWidth: true
            // A layout in a layout grows by default: only the page does here.
            Layout.fillHeight: false
            Layout.topMargin: Tokens.space3
        }
    }
}
