// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer.Design

// Which gauge a run stands beside, "43 m away · on NAVD88", with the mark of
// what opens under it (PairPopover). Small and quiet, as UnitsButton is.
T.AbstractButton {
    id: control

    implicitWidth: control.implicitContentWidth + control.leftPadding + control.rightPadding
    implicitHeight: Tokens.chipHeight
    horizontalPadding: Tokens.space1
    verticalPadding: 0
    spacing: Tokens.space1
    focusPolicy: Qt.StrongFocus

    Accessible.role: Accessible.ButtonMenu
    Accessible.name: qsTr("Gauge compared with")
    Accessible.description: control.text

    Keys.onReturnPressed: control.click()
    Keys.onEnterPressed: control.click()

    contentItem: Item {
        implicitWidth: Math.ceil(line.implicitWidth) + control.spacing + mark.implicitWidth
        implicitHeight: Math.max(line.implicitHeight, mark.implicitHeight)

        TextLabel {
            id: line

            anchors.left: parent.left
            anchors.right: mark.left
            anchors.rightMargin: control.spacing
            anchors.verticalCenter: parent.verticalCenter
            text: control.text
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            Accessible.ignored: true
        }

        Icon {
            id: mark

            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            glyph: Icons.expand_more
            size: Tokens.iconSize - 4
            color: Tokens.textTertiary
        }
    }

    background: RowBackground {
        highlighted: control.hovered || control.pressed
        ringShown: control.visualFocus
    }
}
