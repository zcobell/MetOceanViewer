// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The Add data dialog (docs/gui-design.md §4.9, decision 55): every file
// of AddData's list with its kind, its status and, while it is under way,
// Cancel and, while it runs, a bar; a file not added says why under its
// name. It opens when AddData asks (a batch that needs the user). Closing
// it (Done, Close, Escape) tells AddData at once, as the close starts
// (aboutToHide), not after the exit transition: the files that ended go,
// and a file that ends meanwhile belongs to the silent batch. The options
// pane comes with Phase 6.
DialogFrame {
    id: dialog

    required property AddData addData

    // "Add more…": the Shell opens the file chooser.
    signal addMoreRequested

    objectName: "addDataDialog"
    title: qsTr("Add data")
    subtitle: {
        const pending = dialog.addData.pendingCount;
        if (pending > 0)
            return pending === 1 ? qsTr("Reading 1 file…") : qsTr("Reading %1 files…").arg(pending);
        const added = dialog.addData.addedCount;
        const problems = dialog.addData.problemCount;
        return problems === 0 ? qsTr("%1 added").arg(added) : qsTr("%1 added · %2 not added or with warnings").arg(added).arg(problems);
    }
    glyph: Icons.upload_file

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

    buttons: [
        Button {
            objectName: "addMoreButton"
            glyph: Icons.add
            text: qsTr("Add more…")
            onClicked: dialog.addMoreRequested()
        },
        Button {
            objectName: "doneButton"
            variant: Button.Primary
            text: qsTr("Done")
            onClicked: dialog.close()
        }
    ]

    ColumnLayout {
        objectName: "fileList"
        implicitWidth: 520
        spacing: Tokens.space3

        Repeater {
            model: dialog.addData.files

            delegate: ColumnLayout {
                id: fileRow

                required property int index
                required property string name
                required property string kind
                required property int status
                required property string statusText
                required property string message
                required property bool pending
                required property bool running

                readonly property bool added: fileRow.status === AddFileListModel.Added
                readonly property bool warned: fileRow.added && fileRow.message !== ""
                readonly property bool cancelled: fileRow.status === AddFileListModel.Cancelled

                objectName: `addFile${fileRow.index}`
                Layout.fillWidth: true
                spacing: Tokens.space1

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Tokens.space3

                    Icon {
                        Layout.alignment: Qt.AlignTop
                        glyph: fileRow.pending ? Icons.upload_file : fileRow.warned ? Icons.warning : fileRow.added ? Icons.check_circle : fileRow.cancelled ? Icons.close : fileRow.status === AddFileListModel.Later ? Icons.info : Icons.error
                        filled: !fileRow.pending
                        color: fileRow.pending || fileRow.cancelled ? Tokens.textSecondary : fileRow.warned ? Tokens.warning : fileRow.added ? Tokens.textAccent : fileRow.status === AddFileListModel.Later ? Tokens.textSecondary : Tokens.danger
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0

                        TextLabel {
                            Layout.fillWidth: true
                            text: fileRow.name
                            elide: Text.ElideMiddle
                            font.weight: Tokens.weightMedium
                        }

                        TextLabel {
                            objectName: "statusText"
                            Layout.fillWidth: true
                            text: fileRow.kind === "" ? fileRow.statusText : qsTr("%1 · %2").arg(fileRow.kind).arg(fileRow.statusText)
                            color: Tokens.textSecondary
                            font.pixelSize: Tokens.labelSize
                        }
                    }

                    Button {
                        objectName: "cancelButton"
                        visible: fileRow.pending
                        variant: Button.Quiet
                        text: qsTr("Cancel")
                        Accessible.name: qsTr("Cancel %1").arg(fileRow.name)
                        onClicked: dialog.addData.cancel(fileRow.index)
                    }
                }

                // Running: a bar running across, as the step's own progress
                // is not known. A file that waits (its turn on the queue, a
                // read slot) shows none.
                ProgressBar {
                    objectName: "progress"
                    visible: fileRow.running
                    Layout.fillWidth: true
                    indeterminate: true
                    label: fileRow.statusText
                }

                TextLabel {
                    objectName: "message"
                    visible: fileRow.message !== ""
                    Layout.fillWidth: true
                    text: fileRow.message
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.labelSize
                    wrapMode: Text.Wrap
                }
            }
        }
    }
}
