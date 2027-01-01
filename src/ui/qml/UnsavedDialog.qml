// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// Asks before New, Open or Quit loses what is not saved: shown while
// SessionCommands asks Question.SaveFirst, whose default is Save, or
// Question.DropFiles, which has nothing to save and is as well dismissed: its
// default is Cancel. Escape and Close mean Cancel. At a quit it says too what
// becomes of an export that is still being saved.
DialogFrame {
    id: dialog

    required property SessionCommands session
    required property QuitGuard guard

    // As it was asked: the answer changes them, and the dialog takes a moment to
    // go.
    property int question: SessionCommands.NoQuestion
    property int addingFiles: 0
    property string fileName: ""
    property bool needsFile: false
    property int next: SessionCommands.Nothing
    property string nextFileName: ""

    readonly property bool canSave: dialog.question === SessionCommands.SaveFirst
    readonly property string askNow: {
        switch (dialog.next) {
        case SessionCommands.Open:
            return qsTr("Open another session now?");
        case SessionCommands.Quit:
            return qsTr("Quit now?");
        default:
            return qsTr("Start a new session now?");
        }
    }
    readonly property string goAnyway: {
        switch (dialog.next) {
        case SessionCommands.Open:
            return qsTr("Open anyway");
        case SessionCommands.Quit:
            return qsTr("Quit anyway");
        default:
            return qsTr("Start anyway");
        }
    }
    readonly property string lostWhen: {
        switch (dialog.next) {
        case SessionCommands.Open:
            return qsTr("What you do not save is lost when %1 opens.").arg(dialog.nextFileName);
        case SessionCommands.Quit:
            return qsTr("What you do not save is lost when %1 quits.").arg(Application.displayName);
        default:
            return qsTr("What you do not save is lost when the new session starts.");
        }
    }

    objectName: "unsavedDialog"
    title: {
        if (!dialog.canSave)
            return dialog.askNow;
        return dialog.fileName === "" ? qsTr("Save this session?") : qsTr("Save the changes?");
    }
    glyph: Icons.save

    onOpened: (dialog.canSave ? saveFirst : cancel).forceActiveFocus(Qt.PopupFocusReason)
    onAboutToHide: dialog.session.giveUp(dialog.question)

    Connections {
        target: dialog.session

        function onQuestionChanged() {
            const question = dialog.session.question;
            if (question !== SessionCommands.SaveFirst && question !== SessionCommands.DropFiles) {
                dialog.close();
                return;
            }
            dialog.question = question;
            dialog.addingFiles = dialog.session.addingFiles;
            dialog.fileName = dialog.session.fileName;
            dialog.needsFile = dialog.session.needsFile;
            dialog.next = dialog.session.next;
            dialog.nextFileName = dialog.session.nextFileName;
            dialog.open();
        }
    }

    buttons: [
        Button {
            objectName: "discardButton"
            variant: Button.Danger
            text: dialog.canSave ? qsTr("Don't save") : dialog.goAnyway
            onClicked: dialog.session.discard()
        },
        Button {
            id: cancel

            objectName: "cancelUnsavedButton"
            text: qsTr("Cancel")
            onClicked: dialog.close()
        },
        Button {
            id: saveFirst

            objectName: "saveFirstButton"
            visible: dialog.canSave
            variant: Button.Primary
            // The dots say that it asks where first.
            text: dialog.needsFile ? qsTr("Save…") : qsTr("Save")
            onClicked: dialog.session.saveFirst()
        }
    ]

    // A file's name breaks anywhere: it may have no space.
    component Line: TextLabel {
        Layout.fillWidth: true
        Layout.preferredWidth: 400
        color: Tokens.textSecondary
        wrapMode: Text.Wrap
    }

    ColumnLayout {
        spacing: Tokens.space2

        Line {
            visible: dialog.canSave
            text: dialog.fileName === "" ? qsTr("This session is in no file yet.") : qsTr("%1 has changes that are not saved.").arg(dialog.fileName)
            color: Tokens.textPrimary
        }
        Line {
            visible: dialog.canSave
            text: dialog.lostWhen
        }
        // Not in the title, which a long name would make wider than the window.
        Line {
            visible: !dialog.canSave && dialog.nextFileName !== ""
            text: qsTr("%1 takes the place of this session.").arg(dialog.nextFileName)
            color: Tokens.textPrimary
        }
        Line {
            objectName: "filesDropped"
            visible: dialog.addingFiles > 0
            text: dialog.addingFiles === 1 ? qsTr("A file is still being added to this session. It will be left out.") : qsTr("%1 files are still being added to this session. They will be left out.").arg(dialog.addingFiles)
        }
        Line {
            objectName: "exportLost"
            visible: dialog.next === SessionCommands.Quit && dialog.guard.exporting
            text: qsTr("An export is still being saved. Quitting cancels it: nothing is written, and a file it was to replace stays as it was.")
        }
    }
}
