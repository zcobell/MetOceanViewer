// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// A field for a date, a time or both, typed as text:
// a TextField with a calendar at its end, or, for a time alone, another
// `glyph`. Its user parses what is typed and sets `invalid` with `errorText`
// when it is not a time. `selected` marks, with the accent outline, the
// field a calendar beside it edits. The picture is decoration: a CalendarField
// has a button there, which opens a calendar.
//
//     DateField {
//         Accessible.name: qsTr("From")
//         invalid: errorText !== ""
//         errorText: query.textProblem(text)
//     }
TextField {
    id: control

    property string glyph: Icons.calendar_today
    // The field a calendar beside it edits.
    property bool selected: false

    rightPadding: mark.width + 2 * Tokens.space2

    Icon {
        id: mark

        anchors.right: parent.right
        anchors.rightMargin: Tokens.space2
        anchors.verticalCenter: parent.verticalCenter
        glyph: control.glyph
        size: Tokens.iconSize - 2
        color: control.selected ? Tokens.textAccent : Tokens.textSecondary
        Accessible.ignored: true
    }

    // Drawn over the background's outline; an error's goes before it.
    Rectangle {
        objectName: "dateFieldOutline"
        anchors.fill: parent
        visible: control.selected && !control.invalid
        radius: Tokens.radiusMedium
        color: "transparent"
        border.color: Tokens.accent
        border.width: Tokens.outlineWidth
    }
}
