// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// Asks before the application quits while an export is being saved (decision
// 129; app::QuitGuard): shown while QuitGuard asks. Keep saving is the default;
// Escape and Close mean it too. The export may end meanwhile, which closes the
// question (QuitGuard says what comes then).
DialogFrame {
    id: dialog

    required property QuitGuard guard

    objectName: "quitDialog"
    title: qsTr("An export is still being saved. Quit anyway?")
    glyph: Icons.ios_share

    onOpened: keepSaving.forceActiveFocus(Qt.PopupFocusReason)
    onAboutToHide: dialog.guard.keepSaving()

    Connections {
        target: dialog.guard

        function onAskingChanged() {
            if (dialog.guard.asking)
                dialog.open();
            else
                dialog.close();
        }
    }

    buttons: [
        Button {
            objectName: "quitAnywayButton"
            variant: Button.Danger
            text: qsTr("Quit")
            onClicked: dialog.guard.quitAnyway()
        },
        Button {
            id: keepSaving

            objectName: "keepSavingButton"
            variant: Button.Primary
            text: qsTr("Keep saving")
            onClicked: dialog.close()
        }
    ]

    ColumnLayout {
        TextLabel {
            objectName: "quitConsequence"
            Layout.fillWidth: true
            Layout.preferredWidth: 400
            text: qsTr("Quitting cancels the export: nothing is written, and a file it was to replace stays as it was.")
            color: Tokens.textSecondary
            wrapMode: Text.Wrap
        }
    }
}
