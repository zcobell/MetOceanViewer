// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// Text in the house style (docs/gui-design.md §6.4): always plain text,
// never markup (decision S10). The qml_plain_text gate holds every text
// element written in our QML to this and its siblings; a Basic control's
// own text (Dialog's `title` Label, ToolTip's Text) is not covered until
// G4 replaces it. Body size and the primary text color unless the user of
// it sets others from Tokens; one line, elided at the right, unless it
// sets wrapMode or elide.
Text {
    id: label

    textFormat: Text.PlainText
    color: Tokens.textPrimary
    font.pixelSize: Tokens.bodySize
    elide: Text.ElideRight

    Accessible.role: Accessible.StaticText
    Accessible.name: label.text
}
