// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// A field for a date and time typed as text (docs/gui-design.md §6.4): a
// TextField with a calendar mark at its end. Its user parses what is typed
// and sets `invalid` with `errorText` when it is not a time; the outline
// then takes the danger color, and screen readers hear the error as the
// field's description. `selected` marks, with the accent outline, the
// field a calendar beside it edits.
//
//     DateField {
//         Accessible.name: qsTr("From")
//         text: query.formatInstant(fromMs)
//         invalid: !query.parseInstant(text)
//         errorText: qsTr("Not a date and time")
//     }
TextField {
    id: control

    // What is typed is not a date and time.
    property bool invalid: false
    // Why, said to screen readers and shown by the field's user.
    property string errorText: ""
    // The field a calendar beside it edits.
    property bool selected: false

    rightPadding: mark.width + 2 * Tokens.space2
    Accessible.description: control.invalid ? control.errorText : ""

    Icon {
        id: mark

        anchors.right: parent.right
        anchors.rightMargin: Tokens.space2
        anchors.verticalCenter: parent.verticalCenter
        glyph: Icons.calendar_today
        size: Tokens.iconSize - 2
        color: control.selected ? Tokens.textAccent : Tokens.textSecondary
        Accessible.ignored: true
    }

    // Drawn over the field's own outline: the error's, else the accent's.
    Rectangle {
        objectName: "dateFieldOutline"
        anchors.fill: parent
        visible: control.invalid || control.selected
        radius: Tokens.radiusMedium
        color: "transparent"
        border.color: control.invalid ? Tokens.danger : Tokens.accent
        border.width: Tokens.outlineWidth
    }
}
