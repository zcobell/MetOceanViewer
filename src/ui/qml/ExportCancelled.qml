// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// What a quit does to an export that is still being saved: a line of the
// questions before a quit (QuitDialog.qml, UnsavedDialog.qml).
TextLabel {
    Layout.fillWidth: true
    Layout.preferredWidth: 400
    text: qsTr("Quitting cancels the export under way: nothing is written, and a file it was to replace stays as it was.")
    color: Tokens.textSecondary
    wrapMode: Text.Wrap
}
