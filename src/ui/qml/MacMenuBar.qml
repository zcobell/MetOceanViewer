// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQml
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

    // The native menu bar is not under a dialog's scrim, so its items are
    // disabled while one is open, as the keys are elsewhere: nothing may open
    // over the dialog. But for Quit, which asks its own question.
    readonly property Instantiator holder: Instantiator {
        model: bar.actions.all

        delegate: Binding {
            required property Command modelData

            target: modelData
            property: "heldInMenuBar"
            value: OpenDialogs.anyOpen && modelData !== bar.actions.quit
        }
    }

    // A menu item of a command. Its label is plain text, as every label of
    // the app's is (docs/gui-design.md §3.3); the native menu bar draws
    // its own and ignores it.
    component CommandItem: Basic.MenuItem {
        id: item

        required property Command command

        action: item.command.menuBarAction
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
            command: bar.actions.newSession
        }
        CommandItem {
            command: bar.actions.openSession
        }
        CommandItem {
            command: bar.actions.openRecent
        }
        CommandItem {
            command: bar.actions.saveSession
        }
        CommandItem {
            command: bar.actions.saveSessionAs
        }
        Basic.MenuSeparator {}
        CommandItem {
            command: bar.actions.addData
        }
        CommandItem {
            command: bar.actions.importLegacySession
        }
        CommandItem {
            command: bar.actions.compareStations
        }
        CommandItem {
            command: bar.actions.refresh
        }
        CommandItem {
            command: bar.actions.exportData
        }
        Basic.MenuSeparator {}
        CommandItem {
            command: bar.actions.settings
        }
        CommandItem {
            command: bar.actions.quit
        }
    }
    Basic.Menu {
        title: qsTr("Help")

        CommandItem {
            command: bar.actions.showFirstRunCard
        }
        CommandItem {
            command: bar.actions.keyboardShortcuts
        }
        CommandItem {
            command: bar.actions.documentation
        }
        Basic.MenuSeparator {}
        CommandItem {
            command: bar.actions.checkForUpdates
        }
        CommandItem {
            command: bar.actions.about
        }
    }
}
