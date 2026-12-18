// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The Details panel's frame (docs/gui-design.md §4.7, §6.6), on the right
// while a station is selected: its title and the Close button, which
// clears the selection. G10c fills it: the station's header, the fetch
// state, the statistics, the series and the chart slot.
Card {
    id: frame

    required property Selection selection

    implicitWidth: Tokens.detailsPanelWidth
    padding: Tokens.space5
    Accessible.name: qsTr("Details")

    ColumnLayout {
        width: parent.width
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

        TextLabel {
            objectName: "detailsPlaceholder"
            Layout.fillWidth: true
            text: qsTr("The station's data, statistics and series show here.")
            color: Tokens.textSecondary
            wrapMode: Text.Wrap
        }
    }
}
