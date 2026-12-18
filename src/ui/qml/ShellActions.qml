// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The shell's commands (docs/gui-design.md §6.6, decision 63): what the
// brand menu, the macOS menu bar (decision 75) and the keyboard trigger.
// Each is a Command: its text, icon, keys and whether it is enabled. What
// a command does is the Shell's (Shell.qml), which listens to its
// `triggered`. A command whose feature is not built yet is disabled here,
// with the work package or phase that enables it; its keys exist and do
// nothing until then.
//
// Ctrl is Command on macOS. Escape is no command: each popup and dialog
// closes itself on it, the topmost first.
QtObject {
    // Sessions: phase 6 (decisions 57, 78).
    readonly property Command newSession: Command {
        text: qsTr("New session")
        glyph: Icons.note_add
        keys: "Ctrl+N"
        enabled: false
    }
    readonly property Command openSession: Command {
        text: qsTr("Open session…")
        glyph: Icons.folder_open
        keys: "Ctrl+O"
        enabled: false
    }
    readonly property Command openRecent: Command {
        text: qsTr("Open recent")
        glyph: Icons.history
        enabled: false
    }
    readonly property Command saveSession: Command {
        text: qsTr("Save session")
        glyph: Icons.save
        keys: "Ctrl+S"
        enabled: false
    }
    readonly property Command saveSessionAs: Command {
        text: qsTr("Save session as…")
        glyph: Icons.save_as
        keys: "Ctrl+Shift+S"
        enabled: false
    }

    // G13.
    readonly property Command addData: Command {
        text: qsTr("Add data…")
        glyph: Icons.upload_file
        keys: "Ctrl+Shift+O"
        enabled: false
    }
    // Phase 6.
    readonly property Command importLegacySession: Command {
        text: qsTr("Import legacy session (.mvs)…")
        glyph: Icons.file_open
        enabled: false
    }
    // Phase 5.
    readonly property Command exportData: Command {
        text: qsTr("Export")
        glyph: Icons.ios_share
        enabled: false
    }

    readonly property Command search: Command {
        text: qsTr("Search stations")
        glyph: Icons.search
        keys: "Ctrl+K"
    }
    readonly property Command settings: Command {
        text: qsTr("Settings")
        glyph: Icons.settings
        keys: "Ctrl+,"
    }
    // G12 (ReleaseCheck).
    readonly property Command checkForUpdates: Command {
        text: qsTr("Check for updates")
        glyph: Icons.system_update
        enabled: false
    }
    readonly property Command about: Command {
        text: qsTr("About %1").arg(Application.displayName)
        glyph: Icons.info
    }
    readonly property Command quit: Command {
        text: qsTr("Quit")
        glyph: Icons.logout
        keys: "Ctrl+Q"
    }
}
