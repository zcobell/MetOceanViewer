// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// Asks before New, Open or Quit loses what is not saved: shown while
// SessionCommands asks SessionQuestion.SaveFirst, whose default is Save, or
// SessionQuestion.DropFiles, which has nothing to save and is as well dismissed:
// its default is Cancel. Escape and Close mean Cancel. At a quit it says too what
// becomes of an export that is still being saved.
DialogFrame {
    id: dialog

    required property SessionCommands session
    required property QuitGuard guard

    // It stays as it was asked while the dialog goes. A save can then ask
    // SessionQuestion.Replace about the same wish, and nothing here changes.
    readonly property sessionQuestion asked: dialog.session.question
    readonly property bool canSave: dialog.asked.kind !== SessionQuestion.DropFiles
    // What each wish is called: in the title, when it is lost, on the button, and
    // what becomes of the files still being added.
    readonly property var words: {
        switch (dialog.asked.wish) {
        case SessionQuestion.Open:
            return {
                now: qsTr("Open another session now?"),
                lost: qsTr("Changes you don't save are lost when %1 opens.").arg(dialog.asked.wishFileName),
                anyway: qsTr("Open anyway")
            };
        case SessionQuestion.Quit:
            return {
                now: qsTr("Quit now?"),
                lost: qsTr("Changes you don't save are lost when %1 quits.").arg(Application.displayName),
                anyway: qsTr("Quit anyway")
            };
        default:
            return {
                now: qsTr("Start a new session now?"),
                lost: qsTr("Changes you don't save are lost when the new session starts."),
                anyway: qsTr("Start new session")
            };
        }
    }
    readonly property string filesDropped: {
        const count = dialog.asked.addingFiles;
        if (dialog.asked.wish === SessionQuestion.Quit)
            return count === 1 ? qsTr("A file is still being added to this session. It will not be added.") : qsTr("%1 files are still being added to this session. They will not be added.").arg(count);
        return count === 1 ? qsTr("A file is still being added to this session. It will be left out.") : qsTr("%1 files are still being added to this session. They will be left out.").arg(count);
    }

    objectName: "unsavedDialog"
    title: {
        if (!dialog.canSave)
            return dialog.words.now;
        return dialog.asked.fileName === "" ? qsTr("Save this session?") : qsTr("Save the changes?");
    }
    glyph: Icons.save

    onOpened: (dialog.canSave ? saveFirst : cancel).forceActiveFocus(Qt.PopupFocusReason)
    onAboutToHide: dialog.session.giveUp(dialog.canSave ? SessionQuestion.SaveFirst : SessionQuestion.DropFiles)

    Connections {
        target: dialog.session

        function onQuestionChanged() {
            if (dialog.session.asking && dialog.session.question.kind !== SessionQuestion.Replace)
                dialog.open();
            else
                dialog.close();
        }
    }

    buttons: [
        Button {
            objectName: "discardButton"
            variant: Button.Danger
            text: dialog.canSave ? qsTr("Don't save") : dialog.words.anyway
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
            text: dialog.asked.needsFile ? qsTr("Save…") : qsTr("Save")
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
            text: dialog.asked.fileName === "" ? qsTr("This session has not been saved to a file yet.") : qsTr("%1 has changes that are not saved.").arg(dialog.asked.fileName)
            color: Tokens.textPrimary
        }
        Line {
            visible: dialog.canSave
            text: dialog.words.lost
        }
        // Not in the title, which a long name would make wider than the window.
        Line {
            visible: !dialog.canSave && dialog.asked.wishFileName !== ""
            text: qsTr("%1 takes the place of this session.").arg(dialog.asked.wishFileName)
            color: Tokens.textPrimary
        }
        Line {
            objectName: "filesDropped"
            visible: dialog.asked.addingFiles > 0
            text: dialog.filesDropped
        }
        ExportCancelled {
            objectName: "exportLost"
            visible: dialog.asked.wish === SessionQuestion.Quit && dialog.guard.exporting
        }
    }
}
