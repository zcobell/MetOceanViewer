// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The brand card's menu (docs/gui-design.md §6.6): the session, data,
// settings and application commands, in the order of the approved mockup.
// The macOS menu bar (MacMenuBar.qml) holds the same commands.
Menu {
    id: menu

    required property ShellActions actions

    CommandRow {
        command: menu.actions.newSession
    }
    CommandRow {
        command: menu.actions.openSession
    }
    CommandRow {
        command: menu.actions.openRecent
    }
    CommandRow {
        command: menu.actions.saveSession
    }
    CommandRow {
        command: menu.actions.saveSessionAs
    }
    MenuSeparator {}
    CommandRow {
        command: menu.actions.addData
    }
    CommandRow {
        command: menu.actions.importLegacySession
    }
    CommandRow {
        command: menu.actions.exportData
    }
    MenuSeparator {}
    CommandRow {
        command: menu.actions.settings
    }
    CommandRow {
        command: menu.actions.checkForUpdates
    }
    CommandRow {
        command: menu.actions.about
    }
    MenuSeparator {}
    CommandRow {
        command: menu.actions.quit
    }
}
