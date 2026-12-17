// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Fixture of qml_plain_text's twin: inside the design directory, a text
// element must set PlainText in its own block.

import QtQuick
import QtQuick.Templates as T

Item {
    Text {
        text: "allowed: plain"
        textFormat: Text.PlainText
    }

    Text {
        textFormat :Text.PlainText // allowed: blanks around the colon
    }

    T.Label {
        text: "rejected: qualified, not plain"
    }

    Text {
        text: "rejected: only a nested element is plain"

        Text {
            textFormat: Text.PlainText
        }
    }

    Text {
        textFormat: Text.AutoText // rejected twice: a markup format, not plain
    }

    TextEdit {
        // rejected: no textFormat
        Component.onCompleted: console.log("textFormat: Text.PlainText")
    }
}
