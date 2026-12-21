// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// One tab of a Rail (docs/gui-design.md §6.4): an icon over its text.
//
//     RailTab { glyph: Icons.database; text: qsTr("Data"); badge: projects.count }
//
// Current, it takes the accent on a tint of it and its icon fills. A
// `badge` above 0 shows that count at the icon's corner; say what it
// counts in Accessible.description, since screen readers do not see it.
// Space, Enter and a click make it current; the focus ring shows on
// keyboard focus. `joined`: something else draws the current tab's tint,
// as the drawer's join does while its panel is open, so the tab draws none
// (two translucent tints would darken where they overlap).
ChoiceButton {
    id: control

    required property string glyph
    required text
    // A count shown at the icon's corner; none when 0.
    property int badge: 0
    property bool joined: false

    // The icon's and text's color, and the hover and press feedback's.
    readonly property color foreground: control.checked ? Tokens.textAccent : Tokens.textSecondary

    // The Rail lays the tabs out in a column and gives them their height,
    // not their width.
    width: control.implicitWidth
    implicitWidth: Tokens.railTabWidth
    implicitHeight: Tokens.railTabHeight
    padding: Tokens.space1

    // A tab, selected while current.
    Accessible.selected: control.checked

    contentItem: Item {
        Column {
            anchors.centerIn: parent
            spacing: Tokens.space1

            Icon {
                id: icon

                anchors.horizontalCenter: parent.horizontalCenter
                glyph: control.glyph
                filled: control.checked
                color: control.foreground

                Rectangle {
                    objectName: "badge"
                    x: parent.width - width / 2
                    y: -height / 2
                    visible: control.badge > 0
                    implicitWidth: Math.max(Tokens.badgeSize, count.implicitWidth + 2 * Tokens.space1)
                    implicitHeight: Tokens.badgeSize
                    radius: height / 2
                    color: Tokens.accent
                    // Cuts the badge out of the icon under it.
                    border.color: Tokens.surfaceSolid
                    border.width: Tokens.badgeRing

                    NumberLabel {
                        id: count

                        anchors.centerIn: parent
                        text: control.badge
                        color: Tokens.textOnAccent
                        font.pixelSize: Tokens.captionSize
                        font.weight: Tokens.weightSemiBold
                        Accessible.ignored: true
                    }
                }
            }

            TextLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                text: control.text
                color: control.foreground
                font.pixelSize: Tokens.captionSize
                font.weight: control.checked ? Tokens.weightSemiBold : Tokens.weightMedium
                // The tab carries the name.
                Accessible.ignored: true
            }
        }
    }

    background: Rectangle {
        radius: Tokens.radiusMedium
        objectName: "railTabBackground"
        color: control.checked && !control.joined ? Tokens.accentSoft : "transparent"

        StateLayer {
            button: control
            color: control.foreground
            radius: parent.radius
        }

        FocusRing {
            visible: control.visualFocus
            radius: parent.radius
        }
    }
}
