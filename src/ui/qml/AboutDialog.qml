// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// Placeholder About box, a house dialog: its title and Close button are in
// DialogFrame's header. The version comes from project(VERSION) through
// QCoreApplication::applicationVersion (mov::ui::set_application_metadata),
// which QtQuick exposes as Application.version.
DialogFrame {
    title: qsTr("About %1").arg(Application.displayName)
    glyph: Icons.info

    TextLabel {
        text: qsTr("Version %1").arg(Application.version)
    }
}
