// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Fixture of qml_plain_text's twin (run.cmake): outside the design
// directory. Each line marked "rejected" must be reported, and nothing else.
// Text { in a comment is not an element; nor is /* Label { */ this one.

import QtQuick
import QtQuick as Q
import QtQuick.Controls.Basic as Basic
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
        text: "allowed: a design control"
    }

    T.Label { // rejected: qualified by a module
        text: "a"
    }

    Q.Text { // rejected: qualified by an alias of QtQuick
    }

    NumberLabel {
        textFormat: Text.StyledText // rejected twice: textFormat, a markup format
    }

    TextLabel {
        textFormat: 4 // rejected: textFormat, whatever its value
    }

    /* A block comment
       over lines,
       Text { Label {
    */
    readonly property string lines: `a template
        TextEdit {
        literal`

    TextLabel {
        textFormat: Text.RichText // rejected twice: textFormat, a markup format
    }

    Component.onCompleted: {
        const f = Text.MarkdownText; // rejected: a markup format
        const g = Qt.RichText; // rejected: a markup format of Qt
        const h = TextEdit.RichText; // rejected: a markup format of TextEdit
        const i = Label.StyledText; // rejected: a markup format of Label
        const j = Text.PlainText;
    }
}
