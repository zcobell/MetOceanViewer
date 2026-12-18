// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The Settings dialog: a placeholder until G12 builds its sections
// (docs/gui-design.md §9: appearance, units and time, map, data sources,
// updates, about). The shell opens it from the brand menu, the settings
// button, its keys and the first-run card's update note.
DialogFrame {
    id: dialog

    // The section to show, by name ("updates"), or "" for the first; G12
    // scrolls to it. Set by openAt, cleared on close.
    property string section: ""

    // Opens the dialog at `section` ("" for the first). The one way the
    // shell opens it.
    function openAt(section: string) {
        dialog.section = section;
        dialog.open();
    }

    onClosed: dialog.section = ""

    title: qsTr("Settings")
    glyph: Icons.settings

    // A placeholder, one line; G12 replaces the body.
    TextLabel {
        text: qsTr("Settings arrive in a later build.")
        color: Tokens.textSecondary
    }
}
