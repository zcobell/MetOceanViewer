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

    // A menu item. Its label is plain text, as every label of the app's is
    // (docs/gui-design.md §3.3); the native menu bar draws its own and ignores
    // it.
    component PlainItem: Basic.MenuItem {
        id: item

        contentItem: TextLabel {
            leftPadding: item.leftPadding
            text: item.text
            color: item.enabled ? Tokens.textPrimary : Tokens.textTertiary
        }
    }
    component CommandItem: PlainItem {
        id: commandItem

        required property Command command

        action: commandItem.command.menuBarAction
    }

    delegate: Basic.MenuBarItem {
        id: barItem

        contentItem: TextLabel {
            text: barItem.text
        }
    }

    Basic.Menu {
        title: qsTr("File")
        // The entry of the menu in it.
        delegate: PlainItem {}

        CommandItem {
            command: bar.actions.newSession
        }
        CommandItem {
            command: bar.actions.openSession
        }
        // RecentMenu's rows.
        Basic.Menu {
            id: recentMenu

            objectName: "macRecentMenu"
            title: qsTr("Open recent")
            enabled: (bar.actions.recentSessions?.rows.length ?? 0) > 0 && !OpenDialogs.anyOpen

            Basic.MenuSeparator {}
            PlainItem {
                text: qsTr("Clear this list")
                onTriggered: bar.actions.recentSessions.clear()
            }

            Instantiator {
                model: bar.actions.recentSessions?.rows ?? []

                delegate: PlainItem {
                    required property recentSession modelData
                    required property int index

                    // One line is all there is, and two folders may each have a
                    // file of this name.
                    text: `${modelData.name} – ${modelData.folder}`
                    onTriggered: bar.actions.recentChosen(index)
                }
                onObjectAdded: (index, item) => recentMenu.insertItem(index, item as PlainItem)
                onObjectRemoved: (index, item) => recentMenu.removeItem(item as PlainItem)
            }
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
