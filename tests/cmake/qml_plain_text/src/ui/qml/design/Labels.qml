// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Fixture of qml_plain_text's twin: inside the design directory, a text
// element must set PlainText in its own block, and every textFormat must
// be PlainText.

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
        textFormat: Text.AutoText // rejected twice: a markup format, not PlainText; so is its Text
    }

    TextEdit {
        // rejected: no textFormat
        Component.onCompleted: console.log("textFormat: Text.PlainText")
    }

    Text {
        textFormat: 4 // rejected: not PlainText; so is its Text
    }

    Text {
        id: changing
        textFormat: Text.PlainText
        states: State {
            name: "rich"
            PropertyChanges {
                changing.textFormat: Text.RichText // rejected twice: a markup format, not PlainText
            }
        }
    }
}
