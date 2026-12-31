// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The pane of the Add data dialog (docs/phase6-design.md §2.1): the selected
// file, and under its name what it asks. Each kind of form has its own fields,
// an item here that shows while its object in AddData is active (HwmFields).
// Of a file that asks nothing: where it is, and why it was not added.
FocusScroller {
    id: pane

    required property AddData addData
    readonly property SelectedFile file: pane.addData.selected

    // The run's station file is wanted: the Shell opens the file chooser.
    signal stationFileRequested
    // The folder that the missing files are in is wanted.
    signal folderRequested

    room: Tokens.space6
    roomBelow: Tokens.space4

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
        text: [pane.file.kind, pane.file.facts].filter(said => said !== "").join(qsTr(" · "))
        color: Tokens.textSecondary
        font.pixelSize: Tokens.labelSize
        wrapMode: Text.Wrap
    }

    HwmFields {
        objectName: "hwmFields"
        Layout.fillWidth: true
        Layout.topMargin: Tokens.space5
        visible: pane.addData.marks.active
        options: pane.addData.marks
    }

    RunFields {
        objectName: "runFields"
        Layout.fillWidth: true
        Layout.topMargin: Tokens.space5
        visible: pane.addData.run.active
        options: pane.addData.run
        onStationFileRequested: pane.stationFileRequested()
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
        // Of a file that a session names and that is not here.
        Flow {
            Layout.fillWidth: true
            Layout.topMargin: Tokens.space2
            visible: pane.file.away
            spacing: Tokens.space2

            Button {
                objectName: "lookInFolder"
                glyph: Icons.folder_open
                text: qsTr("Look in another folder…")
                Accessible.description: qsTr("Looks there for every file of the list that was not found")
                onClicked: pane.folderRequested()
            }
            Button {
                objectName: "openAnyway"
                visible: pane.file.elsewhere
                text: qsTr("Open it")
                onClicked: pane.addData.openAnyway(pane.file.fileKey)
                // The second press of a double click agrees to nothing.
                onDoubleClicked: {}
            }
        }
    }
}
