// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// Text in the house style (docs/gui-design.md §6.4): always plain text,
// never markup (decision S10; the qml_plain_text gate holds every text of
// the application to this and its siblings). Body size and the primary
// text color unless the user of it sets others from Tokens.
Text {
    id: label

    textFormat: Text.PlainText
    color: Tokens.textPrimary
    font.pixelSize: Tokens.bodySize
    elide: Text.ElideRight

    Accessible.role: Accessible.StaticText
    Accessible.name: label.text
}
