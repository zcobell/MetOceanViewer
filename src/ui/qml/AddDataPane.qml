// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The pane of the Add data dialog (docs/phase6-design.md §2.1): the selected
// file, and under its name what it asks. Each kind of form has its own fields,
// an item here that shows while its object in AddData is active (MarksFields).
// Of a file that asks nothing: where it is, and why it was not added.
FocusScroller {
    id: pane

    required property AddData addData
    readonly property SelectedFile file: pane.addData.selected

    room: Tokens.space6

    TextLabel {
        objectName: "paneTitle"
        Layout.fillWidth: true
        text: pane.file.name
        elide: Text.ElideMiddle
        font.pixelSize: Tokens.paneTitleSize
        font.weight: Tokens.weightSemiBold
        Accessible.role: Accessible.Heading
    }
    TextLabel {
        objectName: "paneKind"
        Layout.fillWidth: true
        Layout.topMargin: Tokens.space1
        visible: pane.file.kind !== ""
        text: pane.file.kind
        color: Tokens.textSecondary
        font.pixelSize: Tokens.labelSize
        wrapMode: Text.Wrap
    }

    MarksFields {
        objectName: "marksFields"
        Layout.fillWidth: true
        Layout.topMargin: Tokens.space5
        visible: pane.addData.marks.active
        options: pane.addData.marks
    }

    // Nothing is asked: how it goes with the file.
    ColumnLayout {
        Layout.fillWidth: true
        Layout.topMargin: Tokens.space5
        visible: !pane.file.needsOptions
        spacing: Tokens.space2

        TextLabel {
            objectName: "paneStatus"
            Layout.fillWidth: true
            text: pane.file.statusText
            font.weight: Tokens.weightMedium
            wrapMode: Text.Wrap
        }
        // Its step's own progress is not known.
        ProgressBar {
            objectName: "progress"
            Layout.fillWidth: true
            visible: pane.file.running
            indeterminate: true
            label: pane.file.statusText
        }
        TextLabel {
            objectName: "message"
            Layout.fillWidth: true
            visible: pane.file.message !== ""
            text: pane.file.message
            color: Tokens.textSecondary
            wrapMode: Text.Wrap
        }
    }
}
