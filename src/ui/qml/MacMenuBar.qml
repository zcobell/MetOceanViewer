// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Controls.Basic as Basic
import MetOceanViewer.Design

// The native macOS menu bar (decision 75; docs/gui-design.md §6.6): the
// brand menu's commands, made only on macOS (Main.qml), where Qt draws a
// MenuBar natively; the tests load it on every OS and check it holds the
// brand menu's commands. Its items show the commands' key equivalents and
// handle the keys (decision 102): Main.qml sets the commands'
// `keysInMenuBar` with it (Command.qml). That Qt moves Settings, About and
// Quit into the application menu by their text is unverified until a run
// on a Mac.
Basic.MenuBar {
    id: bar

    required property ShellActions actions

    // A menu item of a command. Its label is plain text, as every label of
    // the app's is (docs/gui-design.md §3.3); the native menu bar draws
    // its own and ignores it.
    component CommandItem: Basic.MenuItem {
        id: item

        contentItem: TextLabel {
            leftPadding: item.leftPadding
            text: item.text
            color: item.enabled ? Tokens.textPrimary : Tokens.textTertiary
        }
    }

    delegate: Basic.MenuBarItem {
        id: barItem

        contentItem: TextLabel {
            text: barItem.text
        }
    }

    Basic.Menu {
        title: qsTr("File")

        CommandItem {
            action: bar.actions.newSession
        }
        CommandItem {
            action: bar.actions.openSession
        }
        CommandItem {
            action: bar.actions.openRecent
        }
        CommandItem {
            action: bar.actions.saveSession
        }
        CommandItem {
            action: bar.actions.saveSessionAs
        }
        Basic.MenuSeparator {}
        CommandItem {
            action: bar.actions.addData
        }
        CommandItem {
            action: bar.actions.importLegacySession
        }
        CommandItem {
            action: bar.actions.exportData
        }
        Basic.MenuSeparator {}
        CommandItem {
            action: bar.actions.settings
        }
        CommandItem {
            action: bar.actions.quit
        }
    }
    Basic.Menu {
        title: qsTr("Help")

        CommandItem {
            action: bar.actions.showFirstRunCard
        }
        CommandItem {
            action: bar.actions.keyboardShortcuts
        }
        CommandItem {
            action: bar.actions.documentation
        }
        Basic.MenuSeparator {}
        CommandItem {
            action: bar.actions.checkForUpdates
        }
        CommandItem {
            action: bar.actions.about
        }
    }
}
