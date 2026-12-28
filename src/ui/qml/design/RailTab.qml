// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// One tab of a Rail (docs/gui-design.md §6.4): an icon over its text.
//
//     RailTab { glyph: Icons.database; text: qsTr("Data"); badge: projects.count }
//
// Current, it takes the accent on a tint of it and its icon fills, while its
// panel shows (`panelOpen`, true unless the panel can close); with its panel
// closed it is a plain button. A `badge` above 0 shows that count at the icon's
// corner; say what it counts in Accessible.description, since screen readers do
// not see it. Space, Enter and a click make it current; the focus ring shows on
// keyboard focus. `joined`: the open tab is drawn on its panel's own surface,
// which runs under it (RailStrip), so it draws no tint and no hover.
ChoiceButton {
    id: control

    required property string glyph
    required text
    // A count shown at the icon's corner; none when 0.
    property int badge: 0
    property bool panelOpen: true
    property bool joined: false

    // This tab's panel shows.
    readonly property bool open: control.checked && control.panelOpen
    // The icon's and text's color, and the hover and press feedback's.
    readonly property color foreground: control.open ? Tokens.textAccent : Tokens.textSecondary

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
                filled: control.open
                color: control.foreground

                CountBadge {
                    count: control.badge
                }
            }

            TextLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                text: control.text
                color: control.foreground
                font.pixelSize: Tokens.captionSize
                font.weight: control.open ? Tokens.weightSemiBold : Tokens.weightMedium
                // The tab carries the name.
                Accessible.ignored: true
            }
        }
    }

    background: Rectangle {
        radius: Tokens.radiusMedium
        objectName: "railTabBackground"
        color: control.open && !control.joined ? Tokens.accentSoft : "transparent"

        StateLayer {
            visible: !(control.open && control.joined)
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
