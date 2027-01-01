// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick.Dialogs as Dialogs
import MetOceanViewer

// Where to save a session: the platform's save dialog where there is one, Qt's
// own otherwise. It writes the name as typed, with no ending added: see
// ExportFileDialog.qml.
Dialogs.FileDialog {
    id: chooser

    required property SessionCommands session

    // Opens on `file`, in its folder.
    function choose(file: url) {
        chooser.selectedFile = file;
        chooser.open();
        // What waits for the save would wait for good.
        if (!chooser.visible)
            chooser.session.saveDismissed();
    }

    title: qsTr("Save session")
    fileMode: Dialogs.FileDialog.SaveFile
    // Sessions only: Windows and macOS add the ending of the filter.
    nameFilters: [chooser.session.nameFilters[0]]

    onAccepted: chooser.session.saveTo(chooser.selectedFile)
    onRejected: chooser.session.saveDismissed()
}
