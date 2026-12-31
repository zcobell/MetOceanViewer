// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer.Design

// The chart's units line as a button (docs/gui-design.md §4.7, decision
// 120): the units and datum ("m above MLLW"), the display zone, and a
// chevron; it opens the units quick menu (DetailsPanel). Small and quiet,
// as the line it replaces; its outline and the focus ring show on hover
// and keyboard focus. The line never elides: the zone shows as its
// abbreviation ("UTC"), which elides first. Screen readers hear "Units and
// time zone", the line and the zone's full name as its description.
T.AbstractButton {
    id: control

    // The display zone's name, for screen readers.
    required property string zoneName
    // Its abbreviation at the times shown, as the line has it.
    required property string zoneAbbreviation
    // The least width that shows the whole line (the zone elided away).
    readonly property real leastWidth: line.implicitWidth + mark.implicitWidth + 2 * control.spacing + control.leftPadding + control.rightPadding

    implicitWidth: control.implicitContentWidth + control.leftPadding + control.rightPadding
    implicitHeight: Math.max(Tokens.chipHeight, control.implicitContentHeight + control.topPadding + control.bottomPadding)
    horizontalPadding: Tokens.space1
    verticalPadding: 0
    spacing: Tokens.space1
    focusPolicy: Qt.StrongFocus

    Accessible.role: Accessible.ButtonMenu
    Accessible.name: qsTr("Units and time zone")
    Accessible.description: qsTr("%1, %2").arg(control.text).arg(control.zoneName)

    Keys.onReturnPressed: control.click()
    Keys.onEnterPressed: control.click()

    contentItem: Item {
        implicitWidth: line.implicitWidth + zone.implicitWidth + mark.implicitWidth + 2 * control.spacing
        implicitHeight: Math.max(line.implicitHeight, mark.implicitHeight)

        TextLabel {
            id: line

            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            text: control.text
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            Accessible.ignored: true
        }

        TextLabel {
            id: zone

            anchors.left: line.right
            anchors.leftMargin: control.spacing
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(zone.implicitWidth, Math.max(0, parent.width - line.width - mark.implicitWidth - 2 * control.spacing))
            text: qsTr("· %1").arg(control.zoneAbbreviation)
            color: Tokens.textTertiary
            font.pixelSize: Tokens.captionSize
            Accessible.ignored: true
        }

        Icon {
            id: mark

            anchors.left: zone.right
            anchors.leftMargin: control.spacing
            anchors.verticalCenter: parent.verticalCenter
            glyph: Icons.expand_more
            size: Tokens.iconSize - 4
            color: Tokens.textTertiary
        }
    }

    background: Rectangle {
        radius: Tokens.radiusSmall
        color: control.hovered ? Tokens.surfaceHover : "transparent"

        FocusRing {
            visible: control.visualFocus
            radius: parent.radius
        }
    }
}
