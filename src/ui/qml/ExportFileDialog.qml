// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick.Dialogs as Dialogs
import MetOceanViewer

// Where to save an export (docs/chart-design.md §7.4): the platform's save
// dialog where there is one, Qt's own otherwise. It ends the FileSaver's
// proposal: accepted, the file is written; dismissed, it is dropped.
//
// It must not write a file that nobody was asked about. So it sets no
// defaultSuffix: Qt adds that after the dialog has closed, and Qt's own dialog,
// GTK's and the desktop portal's ask only about the name as typed ("water"),
// not about the file it would become ("water.csv"). Without one they write the
// name as typed, and macOS and Windows still add the filter's suffix before
// they ask.
Dialogs.FileDialog {
    id: chooser

    required property FileSaver saver

    // Opens on `file`, in its folder, for files that `nameFilter` names.
    function choose(file: url, nameFilter: string) {
        chooser.nameFilters = [nameFilter];
        chooser.selectedFile = file;
        chooser.open();
        // A proposal that nobody is asked about would keep all others out.
        if (!chooser.visible)
            chooser.saver.dropProposal();
    }

    title: qsTr("Export")
    fileMode: Dialogs.FileDialog.SaveFile

    onAccepted: chooser.saver.saveTo(chooser.selectedFile)
    onRejected: chooser.saver.dropProposal()
}
