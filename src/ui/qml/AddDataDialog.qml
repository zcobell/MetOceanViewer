// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer.Design

// The Add data dialog (docs/gui-design.md §4.9, docs/phase6-design.md §2.1,
// decisions 55 and 143): AddData's files at the left, each with where it is,
// and at the right the pane of the one selected: what it asks, or what came of
// it. "Add" reads that file with the options given, "Add all" every file whose
// options are complete. Both are there always, so that no button comes to be
// where another was pressed, and off while no file needs options.
//
// It opens when AddData asks (a batch that needs the user). Closing it (Done,
// Close, Escape) tells AddData at once, as the close starts (aboutToHide), not
// after the exit transition: the files that ended go, and a file that ends
// meanwhile belongs to the silent batch.
DialogFrame {
    id: dialog

    required property AddData addData
    readonly property bool asking: dialog.addData.askingCount > 0

    // "Add more…": the Shell opens the file chooser.
    signal addMoreRequested
    // The same for the station file of a run.
    signal stationFileRequested
    // The same for the folder that missing files are in.
    signal folderRequested

    // Adds, and puts the focus where the user goes on: the button that was
    // pressed may be off now, or wait for the next file's options.
    function add(button: Item, start: var) {
        const reason = (button as Button).focusReason;
        start();
        if (!dialog.asking)
            QuietFocus.give(doneButton, reason);
        else if (!button.enabled)
            QuietFocus.give(files.selectedItem(), reason);
    }

    objectName: "addDataDialog"
    title: qsTr("Add data")
    subtitle: {
        const {
            pendingCount,
            askingCount,
            addedCount,
            problemCount
        } = dialog.addData;
        const parts = [];
        if (pendingCount > 0)
            parts.push(pendingCount === 1 ? qsTr("Reading 1 file…") : qsTr("Reading %1 files…").arg(pendingCount));
        if (askingCount > 0)
            parts.push(askingCount === 1 ? qsTr("1 file needs options") : qsTr("%1 files need options").arg(askingCount));
        if (addedCount > 0)
            parts.push(qsTr("%1 added").arg(addedCount));
        if (problemCount > 0)
            parts.push(qsTr("%1 not added or with warnings").arg(problemCount));
        return parts.join(qsTr(" · "));
    }
    glyph: Icons.upload_file
    bodyPadding: 0

    onAboutToHide: dialog.addData.closeDialog()

    Connections {
        target: dialog.addData

        function onDialogOpenChanged() {
            if (dialog.addData.dialogOpen)
                dialog.open();
            else
                dialog.close();
        }
    }

    leadingButtons: Button {
        objectName: "addMoreButton"
        glyph: Icons.add
        text: qsTr("Add more…")
        onClicked: dialog.addMoreRequested()
    }
    buttons: [
        Button {
            id: doneButton

            objectName: "doneButton"
            variant: dialog.asking ? Button.Quiet : Button.Primary
            text: dialog.asking ? qsTr("Close") : qsTr("Done")
            onClicked: dialog.close()
        },
        Button {
            id: addAllButton

            objectName: "addAllButton"
            enabled: dialog.addData.readyCount > 0
            text: qsTr("Add all")
            onClicked: dialog.add(addAllButton, () => dialog.addData.addAll())
        },
        Button {
            id: addButton

            objectName: "addButton"
            variant: dialog.asking ? Button.Primary : Button.Quiet
            enabled: dialog.addData.selected.complete
            text: qsTr("Add")
            onClicked: dialog.add(addButton, () => dialog.addData.add(dialog.addData.selected.row))
            // The second press of a double click would add the next file, which
            // the user has not read.
            onDoubleClicked: {}
        }
    ]

    Item {
        width: parent ? parent.width : implicitWidth
        height: parent ? parent.height : implicitHeight
        implicitWidth: Tokens.addDataWidth
        implicitHeight: Tokens.addDataHeight

        AddFileList {
            id: files

            objectName: "fileList"
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: Tokens.fileListWidth
            addData: dialog.addData
        }

        Rectangle {
            id: divider

            anchors.left: files.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: Tokens.outlineWidth
            color: Tokens.divider
        }

        AddDataPane {
            objectName: "addDataPane"
            anchors.left: divider.right
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            addData: dialog.addData
            onStationFileRequested: dialog.stationFileRequested()
            onFolderRequested: dialog.folderRequested()
        }
    }
}
