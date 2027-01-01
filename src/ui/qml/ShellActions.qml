// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The shell's commands (docs/gui-design.md §6.6, decision 63): what the
// brand menu, the macOS menu bar (decision 75) and the keyboard trigger.
// Each is a Command: its text, icon, keys and whether it is enabled. What
// a command does is the Shell's (Shell.qml), which listens to its
// `triggered`.
//
// Ctrl is Command on macOS. Escape is no command: each popup and dialog
// closes itself on it, the topmost first.
QtObject {
    id: actions

    // The native menu bar handles the commands' keys (macOS; Command.qml).
    property bool keysInMenuBar: false
    // The export dialog can be opened: it has something to do, and its save
    // dialog is not open (Shell.qml).
    property bool canOpenExport: false
    // There are stations to compare (Shell.qml).
    property bool canCompare: false
    // What the card shows can be fetched again (Shell.qml).
    property bool canRefresh: false
    // The rows of the menu that openRecent opens (RecentMenu.qml, MacMenuBar.qml).
    property RecentSessions recentSessions: null
    signal recentChosen(session: recentSession)

    // Every command, in the brand menu's order: what the keyboard
    // shortcuts list shows (tests/ui/test_shell.cpp checks it is whole).
    readonly property list<Command> all: [actions.newSession, actions.openSession, actions.openRecent, actions.clearRecent, actions.saveSession, actions.saveSessionAs, actions.addData, actions.compareStations, actions.refresh, actions.exportData, actions.search, actions.settings, actions.showFirstRunCard, actions.keyboardShortcuts, actions.documentation, actions.checkForUpdates, actions.about, actions.quit]

    readonly property Command newSession: Command {
        text: qsTr("New session")
        glyph: Icons.note_add
        keysInMenuBar: actions.keysInMenuBar
        keys: "Ctrl+N"
    }
    readonly property Command openSession: Command {
        text: qsTr("Open session…")
        glyph: Icons.folder_open
        keysInMenuBar: actions.keysInMenuBar
        keys: "Ctrl+O"
    }
    // No row triggers it: it is the menu of the recent sessions, which has their
    // rows and clearRecent's.
    readonly property Command openRecent: Command {
        text: qsTr("Open recent")
        glyph: Icons.history
        keysInMenuBar: actions.keysInMenuBar
        // Not by a model's count, which does not tell when it becomes 0.
        enabled: (actions.recentSessions?.rows.length ?? 0) > 0
    }
    readonly property Command clearRecent: Command {
        text: qsTr("Clear this list")
        keysInMenuBar: actions.keysInMenuBar
        enabled: actions.openRecent.enabled
    }
    readonly property Command saveSession: Command {
        text: qsTr("Save session")
        glyph: Icons.save
        keysInMenuBar: actions.keysInMenuBar
        keys: "Ctrl+S"
    }
    readonly property Command saveSessionAs: Command {
        text: qsTr("Save session as…")
        glyph: Icons.save_as
        keysInMenuBar: actions.keysInMenuBar
        keys: "Ctrl+Shift+S"
    }

    readonly property Command addData: Command {
        text: qsTr("Add data…")
        glyph: Icons.upload_file
        keysInMenuBar: actions.keysInMenuBar
        keys: "Ctrl+Shift+O"
    }
    // Shows the compared stations, also when no card is open to do it from
    // (chart-design §7.3). PROVISIONAL.
    readonly property Command compareStations: Command {
        text: qsTr("Compare stations")
        glyph: Icons.stacked_line_chart
        keysInMenuBar: actions.keysInMenuBar
        enabled: actions.canCompare
    }
    // Fetches what the card shows again, as its button does. The keys are the
    // first of the platform's own (QKeySequence::Refresh): F5, and ⌘R on macOS.
    readonly property Command refresh: Command {
        text: qsTr("Refresh")
        glyph: Icons.refresh
        keysInMenuBar: actions.keysInMenuBar
        keys: Qt.platform.os === "osx" ? "Ctrl+R" : "F5"
        enabled: actions.canRefresh
    }
    // Opens the export dialog (chart-design §7.4), as the button in Details does.
    readonly property Command exportData: Command {
        text: qsTr("Export…")
        glyph: Icons.ios_share
        keysInMenuBar: actions.keysInMenuBar
        enabled: actions.canOpenExport
    }

    readonly property Command search: Command {
        text: qsTr("Search stations")
        glyph: Icons.search
        keysInMenuBar: actions.keysInMenuBar
        keys: "Ctrl+K"
    }
    readonly property Command settings: Command {
        text: qsTr("Settings")
        glyph: Icons.settings
        keysInMenuBar: actions.keysInMenuBar
        keys: "Ctrl+,"
    }
    // Help (decision 101).
    readonly property Command showFirstRunCard: Command {
        text: qsTr("Show welcome card")
        glyph: Icons.waving_hand
        keysInMenuBar: actions.keysInMenuBar
    }
    readonly property Command keyboardShortcuts: Command {
        text: qsTr("Keyboard shortcuts")
        glyph: Icons.keyboard
        keysInMenuBar: actions.keysInMenuBar
    }
    readonly property Command documentation: Command {
        text: qsTr("Documentation")
        glyph: Icons.menu_book
        keysInMenuBar: actions.keysInMenuBar
    }
    // ReleaseCheck.checkNow (the Shell).
    readonly property Command checkForUpdates: Command {
        text: qsTr("Check for updates")
        glyph: Icons.system_update
        keysInMenuBar: actions.keysInMenuBar
    }
    readonly property Command about: Command {
        text: qsTr("About %1").arg(Application.displayName)
        glyph: Icons.info
        keysInMenuBar: actions.keysInMenuBar
    }
    readonly property Command quit: Command {
        text: qsTr("Quit")
        glyph: Icons.logout
        keysInMenuBar: actions.keysInMenuBar
        keys: "Ctrl+Q"
    }
}
