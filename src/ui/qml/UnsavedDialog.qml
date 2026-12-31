// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// Asks before New, Open or Quit loses what is not saved: shown while
// SessionCommands asks Question.SaveFirst. Save is the default; Escape and Close
// mean Cancel. At a quit it says too what becomes of an export that is still
// being saved.
DialogFrame {
    id: dialog

    required property SessionCommands session
    required property QuitGuard guard

    // As it was asked: the answer changes them, and the dialog takes a moment to
    // go.
    property string fileName: ""
    property bool needsFile: false
    property int next: SessionCommands.Nothing
    property string nextFileName: ""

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
    title: dialog.fileName === "" ? qsTr("Save this session?") : qsTr("Save the changes?")
    glyph: Icons.save

    onOpened: saveFirst.forceActiveFocus(Qt.PopupFocusReason)
    onAboutToHide: dialog.session.giveUp(SessionCommands.SaveFirst)

    Connections {
        target: dialog.session

        function onQuestionChanged() {
            if (dialog.session.question !== SessionCommands.SaveFirst) {
                dialog.close();
                return;
            }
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
            text: qsTr("Don't save")
            onClicked: dialog.session.discard()
        },
        Button {
            objectName: "cancelUnsavedButton"
            text: qsTr("Cancel")
            onClicked: dialog.close()
        },
        Button {
            id: saveFirst

            objectName: "saveFirstButton"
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
            text: dialog.fileName === "" ? qsTr("This session is in no file yet.") : qsTr("%1 has changes that are not saved.").arg(dialog.fileName)
            color: Tokens.textPrimary
        }
        Line {
            text: dialog.lostWhen
        }
        Line {
            objectName: "exportLost"
            visible: dialog.next === SessionCommands.Quit && dialog.guard.exporting
            text: qsTr("An export is still being saved. Quitting cancels it: nothing is written, and a file it was to replace stays as it was.")
        }
    }
}
