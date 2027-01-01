// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// Asks before a save replaces a session's file that another program has changed:
// shown while SessionCommands asks SessionQuestion.Replace. Cancel is the default;
// Escape and Close mean it too.
DialogFrame {
    id: dialog

    required property SessionCommands session

    objectName: "replaceFileDialog"
    title: qsTr("Replace the file?")
    glyph: Icons.save

    onOpened: cancel.forceActiveFocus(Qt.PopupFocusReason)
    onAboutToHide: dialog.session.giveUp(SessionQuestion.Replace)

    Connections {
        target: dialog.session

        function onQuestionChanged() {
            if (dialog.session.asking && dialog.session.question.kind === SessionQuestion.Replace)
                dialog.open();
            else
                dialog.close();
        }
    }

    buttons: [
        Button {
            objectName: "replaceFileButton"
            variant: Button.Danger
            text: qsTr("Replace")
            onClicked: dialog.session.replace()
        },
        Button {
            id: cancel

            objectName: "cancelReplaceButton"
            variant: Button.Primary
            text: qsTr("Cancel")
            onClicked: dialog.close()
        }
    ]

    ColumnLayout {
        TextLabel {
            Layout.fillWidth: true
            Layout.preferredWidth: 400
            // A file's name breaks anywhere: it may have no space.
            wrapMode: Text.Wrap
            text: qsTr("Another program has changed %1 since you opened or saved it. Replacing it loses what that program wrote.").arg(dialog.session.question.fileName)
            color: Tokens.textSecondary
        }
    }
}
