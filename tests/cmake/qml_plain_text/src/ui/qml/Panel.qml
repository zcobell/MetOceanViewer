// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Fixture of qml_plain_text's twin (run.cmake): outside the design
// directory. Each line marked "rejected" must be reported, and nothing else.
// Text { in a comment is not an element; nor is /* Label { */ this one.

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T
import MetOceanViewer.Design

Item {
    property Text plain
    property string markup: "Text { Label { textFormat: Text.RichText"
    property string quoted: 'TextArea {'
    property string template: `TextEdit { ${"Label {"}`

    Text { // rejected: Text
        text: "a"
    }

    Label{
        // rejected: Label
    }

    ListView {
        delegate: TextEdit {
            // rejected: TextEdit, after a colon
        }
    }

    Column { TextArea { } } // rejected: TextArea, after a brace

    TextLabel {
        text: "allowed: a house text"
    }

    T.Label {
        text: "allowed: a qualified type"
    }

    NumberLabel {
        textFormat: Text.StyledText // rejected: a markup format
    }

    Component.onCompleted: {
        const f = Text.MarkdownText; // rejected: a markup format
        const g = Text.PlainText;
    }
}
