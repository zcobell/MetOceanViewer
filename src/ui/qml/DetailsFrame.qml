// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The Details panel's frame (docs/gui-design.md §4.7, §6.6), on the right
// while a station is selected: its title, the Close button, which clears
// the selection, and its content, the items declared inside it (a default
// content slot). G10c fills the slot: the station's header, the fetch
// state, the statistics, the series and the chart; the frame keeps the
// Close button and its height cap (the Shell's).
//
// When it hides with the focus inside (Close, or the selection cleared
// elsewhere), the focus goes to `focusFallback`, the map (FocusReturn).
Card {
    id: frame

    required property Selection selection
    // Where the focus goes when the frame hides with it.
    property Item focusFallback: null
    // The content, under the title.
    default property alias content: slot.data

    implicitWidth: Tokens.detailsPanelWidth
    padding: Tokens.space5
    Accessible.name: qsTr("Details")

    // Set, not declared as a child: a child of this file would go to the
    // content slot.
    contentItem: ColumnLayout {
        spacing: Tokens.space4

        RowLayout {
            Layout.fillWidth: true
            spacing: Tokens.space3

            TextLabel {
                Layout.fillWidth: true
                text: qsTr("Details")
                font.pixelSize: Tokens.titleSize
                font.weight: Tokens.weightSemiBold
                Accessible.role: Accessible.Heading
            }

            IconButton {
                objectName: "detailsCloseButton"
                glyph: Icons.close
                text: qsTr("Close details")
                onClicked: frame.selection.clear()
            }
        }

        ColumnLayout {
            id: slot

            Layout.fillWidth: true
            spacing: Tokens.space4
        }
    }

    readonly property FocusReturn focusReturn: FocusReturn {
        area: frame
        fallback: frame.focusFallback
    }
}
