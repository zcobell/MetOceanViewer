// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// A field for a date, with a time or without, typed as text. Its user parses
// what is typed and sets `invalid` with `errorText` when it is not a time.
// `selected` marks, with the accent outline, the field a calendar beside it
// edits. It has no picture of a calendar, which would look like a button: a
// CalendarField has the button too, which opens a calendar.
//
//     DateField {
//         Accessible.name: qsTr("From")
//         invalid: errorText !== ""
//         errorText: query.textProblem(text)
//     }
TextField {
    id: control

    // The field a calendar beside it edits.
    property bool selected: false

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
