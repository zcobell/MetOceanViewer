// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// A release's notes, from the update toast's Details (docs/gui-design.md
// §4.11). The notes are the server's raw text: shown as plain text only,
// so markup in them is never rendered (B23; TextLabel is plain text), and
// scrolled when long. Download opens the release's page.
DialogFrame {
    id: dialog

    // The release's page, for Download.
    property url releaseUrl
    // The notes as GitHub sent them.
    property string notes: ""

    // Download: the shell opens the page.
    signal linkRequested(url link)

    // Shows `notes` under `title` ("Version 5.1.0").
    function showNotes(title: string, notes: string, releaseUrl: url) {
        dialog.title = title;
        dialog.notes = notes;
        dialog.releaseUrl = releaseUrl;
        dialog.open();
    }

    title: qsTr("Release notes")
    subtitle: qsTr("Release notes")
    glyph: Icons.system_update

    Flickable {
        implicitWidth: 560
        implicitHeight: Math.min(notesLabel.implicitHeight, 400)
        contentWidth: width
        contentHeight: notesLabel.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        TextLabel {
            id: notesLabel

            objectName: "releaseNotes"
            width: parent.width
            text: dialog.notes === "" ? qsTr("This release has no notes.") : dialog.notes
            wrapMode: Text.Wrap
        }
    }

    buttons: Button {
        objectName: "downloadButton"
        variant: Button.Primary
        glyph: Icons.download
        text: qsTr("Download")
        onClicked: {
            dialog.linkRequested(dialog.releaseUrl);
            dialog.close();
        }
    }
}
